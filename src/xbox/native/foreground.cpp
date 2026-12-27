#include "roster.h"
#include <pbkit/pbkit.h>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace tsx {
namespace {
constexpr float radians=.017453292519943295f;

// Rotate two local basis axes, holding the authored pivot fixed in view
// space. The paired side pieces also travel with the slide along local Z.
Matrix pivotPose(const Matrix &base,Point pivot,unsigned axis,float degrees,float travel)
{
    Matrix result=base;
    const unsigned i=(axis+1)%3,j=(axis+2)%3;
    const auto &a=base.rows[i],&b=base.rows[j];
    const float c=std::cos(degrees*radians),s=std::sin(degrees*radians);
    result.rows[i]={a.x*c+b.x*s,a.y*c+b.y*s,a.z*c+b.z*s,0};
    result.rows[j]={b.x*c-a.x*s,b.y*c-a.y*s,b.z*c-a.z*s,0};
    auto &t=result.rows[3];
    const float coords[]={pivot.x,pivot.y,pivot.z};
    for (unsigned k=0;k<3;++k) {
        const auto &u=base.rows[k],&v=result.rows[k];
        t.x+=coords[k]*(u.x-v.x);
        t.y+=coords[k]*(u.y-v.y);
        t.z+=coords[k]*(u.z-v.z);
    }
    t.x+=travel*base.rows[2].x;
    t.y+=travel*base.rows[2].y;
    t.z+=travel*base.rows[2].z;
    return result;
}

// Calculate the same hand transform at a simulation event or display time.
struct GunFrame {
    float shiftX,shiftY,tilt,c,s;
    Point vibration;
    GunFrame(const PlayerView &view,const Movement &motion,unsigned local,
             int primary,float stride,Point wave)
    {
        const float phase=stride*360*radians;
        const auto velocity=motion.momentum;
        const float swing=.1f*std::sqrt(velocity.x*velocity.x+velocity.z*velocity.z);
        shiftX=swing*std::sin(phase);
        shiftY=swing*std::sin(2*phase+45*radians);
        const bool reduced=(primary>=14 && primary<=18) || primary==25;
        const float gain=(reduced ? .2f : 1.f)*view.fov*.5f*radians;
        const float turn=180*radians-motion.reticleX*gain*(local==2 ? 2 : 1);
        tilt=motion.reticleY*gain;
        c=std::cos(turn);
        s=std::sin(turn);
        vibration=wave;
    }
    Matrix pose(unsigned hand,Point offset,const RecoilPose &r,const ReloadMotion &reload) const
    {
        const float angle=tilt+(r.pitch+reload.pitch)*radians;
        const float u=std::cos(angle),v=std::sin(angle);
        const float shake=r.shake;
        const float x=(hand ? -offset.x : offset.x)+shiftX+r.drift.x;
        const float y=offset.y+shiftY+r.drift.y-reload.drop;
        const float z=offset.z+r.kick+r.drift.z;
        Matrix result={{{c,0,-s,0},{s*v,u,c*v,0},{s*u,-v,c*u,0},
                      {x+shake*vibration.x,y+shake*vibration.y,
                       z+shake*vibration.z,1}}};
        if (r.roll || reload.roll) {
            const float roll=(r.roll+(hand ? -reload.roll : reload.roll))*radians;
            const float cr=std::cos(roll),sr=std::sin(roll);
            result.rows[0]={c*cr+s*v*sr,u*sr,-s*cr+c*v*sr,0};
            result.rows[1]={s*v*cr-c*sr,u*cr,c*v*cr+s*sr,0};
        }
        return result;
    }
};

Matrix seatShell(Matrix barrel,Point seat)
{
    auto &t=barrel.rows[3];
    const float xyz[]={seat.x,seat.y,seat.z};
    for (unsigned i=0;i<3;++i) {
        const auto axis=barrel.rows[i];
        t.x+=axis.x*xyz[i];
        t.y+=axis.y*xyz[i];
        t.z+=axis.z*xyz[i];
    }
    return barrel;
}

// Project the vertices of the box clipped against the foreground near
// plane. A positive-W projection reaches each extremum at a vertex,
// including intersections on the twelve original edges. Keep a small
// safety margin in front of the 0.015 lens plane and round outwards.
void includePose(Clip &region,const Camera &camera,const LocalBounds &box,
                 const Matrix &pose,unsigned &nearBoxes)
{
    constexpr float guard=.014f;
    const auto &v=camera.view;
    const auto *m=v.projectionView.rows;
    const Clip full=camera.viewport;
    auto include=[&](Point p) {
        const float u=p.x*m[0].x/p.z, a=p.y*m[1].y/p.z;
        const int px=int(std::clamp(v.bias.x+v.scale.x*u,float(full.left),float(full.right)));
        const int py=int(std::clamp(v.bias.y+v.scale.y*a,float(full.top),float(full.bottom)));
        region.left=std::min(region.left,px-3);
        region.right=std::max(region.right,px+4);
        region.top=std::min(region.top,py-3);
        region.bottom=std::max(region.bottom,py+4);
    };
    const auto *r=pose.rows;
    Point corners[8];
    unsigned inside=0;
    for (unsigned i=0;i<8;++i) {
        const float x=i&1 ? box.maxX : box.minX;
        const float y=i&2 ? box.maxY : box.minY;
        const float z=i&4 ? box.maxZ : box.minZ;
        auto &p=corners[i];
        p={x*r[0].x+y*r[1].x+z*r[2].x+r[3].x,
           x*r[0].y+y*r[1].y+z*r[2].y+r[3].y,
          -(x*r[0].z+y*r[1].z+z*r[2].z+r[3].z)};
        if (p.z>=guard) {
            inside|=1u<<i;
            include(p);
        }
    }
    if (inside==255 || !inside) return;
    ++nearBoxes;
    for (unsigned axis=1;axis<=4;axis*=2) {
        for (unsigned i=0;i<8;++i) if (!(i&axis)) {
            const auto a=corners[i],b=corners[i|axis];
            if ((a.z>=guard)==(b.z>=guard)) continue;
            const float t=(guard-a.z)/(b.z-a.z);
            include({a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),guard});
        }
    }
}

bool clearDepth(Commands &out,Clip clip)
{
    if (clip.left>=clip.right || clip.top>=clip.bottom) return true;
    if (!out.reserve(24)) return false;
    const unsigned channel=uint32_t(SUBCH_3D)<<13;
    *out.cursor++=(16u<<18)|channel|NV097_SET_WINDOW_CLIP_HORIZONTAL;
    for (unsigned i=0;i<8;++i) *out.cursor++=unsigned(outputMode.width-1)<<16;
    for (unsigned i=0;i<8;++i) *out.cursor++=unsigned(outputMode.height-1)<<16;
    *out.cursor++=(2u<<18)|channel|NV097_SET_CLEAR_RECT_HORIZONTAL;
    *out.cursor++=unsigned(clip.left)|(unsigned(clip.right-1)<<16);
    *out.cursor++=unsigned(clip.top)|(unsigned(clip.bottom-1)<<16);
    *out.cursor++=(3u<<18)|channel|NV097_SET_ZSTENCIL_CLEAR_VALUE;
    *out.cursor++=0;
    *out.cursor++=0;
    *out.cursor++=1; // Z only
    return true;
}

Matrix viewBasis(const PlayerView &view)
{
    const float yaw=(view.yaw+view.yawOffset)*radians;
    const float pitch=(view.pitch+view.pitchOffset)*radians;
    const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
    return Matrix{{{-cy,0,sy,0},{-sy*sp,cp,-cy*sp,0},{-sy*cp,-sp,-cy*cp,0},{0,0,0,1}}};
}

// Convert a local axis through the camera basis for the player's room lights.
Float4 projectLights(Float4 axis,const Matrix &basis,const Matrix &directions)
{
    const auto *b=basis.rows;
    const float x=axis.x*b[0].x+axis.y*b[1].x+axis.z*b[2].x;
    const float y=axis.x*b[0].y+axis.y*b[1].y+axis.z*b[2].y;
    const float z=axis.x*b[0].z+axis.y*b[1].z+axis.z*b[2].z;
    const auto *d=directions.rows;
    return {x*d[0].x+y*d[1].x+z*d[2].x,x*d[0].y+y*d[1].y+z*d[2].y,0,0};
}
}

bool Roster::drawPunch(Commands &out,const Camera &camera,unsigned slot)
{
    const auto &a=actors[slot];
    const auto *mesh=a.contactMesh;
    const auto *layers=session.game().environment().modelLayers(a.model);
    if (!mesh || !a.sampled || !layers) return false;
    const auto &head=a.sampled[mesh->rig()[11].output].world.rows[3];
    const float angle=a.yaw*radians;
    Camera close{};
    if (!Lens{60,.015f,8}.project(close,GameWindow::player(slot,local),
            {head.x,head.y,head.z},{head.x+std::sin(angle),head.y,head.z+std::cos(angle)},
            {0,1,0})) return false;
    close.viewport=camera.viewport;
    // The other views can see the full character. Submit only the striking
    // arm here, using the same sampled joints as the contact sweep.
    unsigned words=30+Geometry::actorWords+3;
    for (unsigned pass=0;pass<2;++pass) {
        if (!layers[pass].parts) return false;
        for (unsigned i=0;i<mesh->partCount;++i) {
            const auto &range=layers[pass].parts[i];
            if (mesh->parts()[i].region==4 && range.count)
                words+=ResidentState::maxWords+range.words;
        }
    }
    ActorPalette arm{};
    packActor(arm,*mesh,a.sampled,a.lighting.sources.directions,{},false);
    if (!clearDepth(out,close.viewport.raster()) || !out.reserve(words) ||
        !Geometry::setView(out,close.view) ||
        !Geometry::setActor(out,arm,objects[slot].object.lightColors)) return false;
    ResidentState state{};
    unsigned calls=0;
    for (unsigned pass=0;pass<2;++pass) {
        const auto &layer=layers[pass];
        for (unsigned i=0;i<mesh->partCount;++i) {
            const auto &range=layer.parts[i];
            if (mesh->parts()[i].region!=4 || !range.count) continue;
            if (!state.bind(out,*layer.bank,range.summary.initial,layer.raster,
                            close.viewport,calls)) return false;
            std::memcpy(out.cursor,range.calls,range.words*sizeof(uint32_t));
            out.cursor+=range.words;
            state.binding=range.summary.last;
        }
    }
    return true;
}

Point Roster::handPoint(unsigned slot,unsigned hand,Point marker) const
{
    const auto &state=actors[slot].action;
    const auto &game=session.game();
    const auto choice=state.weapon(hand);
    const auto &weapon=game.map().viewModel(choice);
    const auto &view=game.local().views[slot];
    const GunFrame frame(view,session.motion(slot),local,game.map().equipment(choice).primary,
                         foreground.phase[slot],foreground.shake);
    const auto gun=frame.pose(hand,weapon.offset,foreground.recoil[slot][hand],state.reload[hand]);
    const auto port=seatShell(gun,marker).rows[3];
    const auto world=seatShell(viewBasis(view),{port.x,port.y,port.z}).rows[3];
    return {view.eye.x+world.x,view.eye.y+world.y,view.eye.z+world.z};
}

void Roster::sparkGun(unsigned slot,unsigned hand)
{
    const auto &state=actors[slot].action;
    auto &game=session.game();
    const auto choice=state.weapon(hand);
    const auto &gear=game.map().equipment(choice);
    const auto &weapon=game.map().viewModel(choice);
    const auto &view=game.local().views[slot];
    const GunFrame frame(view,session.motion(slot),local,gear.primary,foreground.phase[slot],foreground.shake);
    const auto gun=frame.pose(hand,weapon.offset,foreground.recoil[slot][hand],state.reload[hand]);
    // The second lever pivot doubles as the spark attachment point.
    const auto lock=seatShell(gun,weapon.pivots[2].origin).rows[3];
    auto basis=viewBasis(view);
    basis.rows[3]={view.eye.x,view.eye.y,view.eye.z,1};
    const auto p=seatShell(basis,{lock.x,lock.y,lock.z}).rows[3];
    effects.gunSparks(slot,{p.x,p.y,p.z},cases.movement[slot]);
}

void Roster::ejectCase(unsigned slot,unsigned hand,bool unloading)
{
    auto &game=session.game();
    auto &state=actors[slot].action;
    auto &r=state.recoil[hand];
    const auto &rule=game.map().cartridge(state.weapon(hand));
    const auto model=rule.model[r.alternate];
    if (!model) return;
    const auto &gear=game.map().equipment(state.weapon(hand));
    const auto &view=game.local().views[slot];
    const GunFrame frame(view,session.motion(slot),local,gear.primary,foreground.phase[slot],foreground.shake);
    const auto gun=frame.pose(hand,game.map().viewModel(state.weapon(hand)).offset,foreground.recoil[slot][hand],state.reload[hand]);
    const Matrix world=viewBasis(view);
    auto rotate=[&](Float4 v) {
        const auto *b=world.rows;
        return Float4{v.x*b[0].x+v.y*b[1].x+v.z*b[2].x,
                      v.x*b[0].y+v.y*b[1].y+v.z*b[2].y,
                      v.x*b[0].z+v.y*b[1].z+v.z*b[2].z,0};
    };
    const auto port=rotate(seatShell(gun,rule.origin).rows[3]);
    const Point delta{port.x,port.y,port.z};
    const auto &graph=game.environment().graph();
    Point origin{view.eye.x+port.x,view.eye.y+port.y,view.eye.z+port.z};
    auto room=uint16_t(graph.follow(view.room,view.eye,delta));
    if (gear.primary==23) {
        if (!unloading) {
            cases.lastPort[slot][hand]=origin;
            cases.lastRoom[slot][hand]=room;
            ++r.spent;
            return;
        }
        origin=cases.lastPort[slot][hand];
        room=cases.lastRoom[slot][hand];
    }
    if (cases.count==caseLimit) {
        cases.first=(cases.first+1)%caseLimit;
        --cases.count;
        ++cases.recycled;
    }
    auto &piece=cases.items[(cases.first+cases.count++)%caseLimit];
    ++cases.spawned;
    piece={};
    piece.model=model;
    piece.floor=view.feet.y;
    for (unsigned i=0;i<3;++i) piece.basis.rows[i]=rotate(gun.rows[i]);
    const auto movement=cases.movement[slot];
    // Keep cosmetic variation out of gameplay's weapon and bot RNG.
    auto noise=[&]() { return 2.f*(float(cases.variation.next())*0x1p-32f)-1.f; };
    const auto u=seatShell(piece.basis,rule.velocity).rows[3];
    auto spread=rule.spread;
    if (gear.primary==23) spread.x-=.03f;
    const auto j=seatShell(piece.basis,spread).rows[3];
    piece.velocity={u.x+noise()*j.x+movement.x,u.y+noise()*j.y+movement.y,u.z+noise()*j.z+movement.z};
    piece.spin={piece.velocity.x*1000,0,piece.velocity.z*1000};
    piece.center={origin.x+piece.velocity.x,origin.y+piece.velocity.y,origin.z+piece.velocity.z};
    piece.room=uint16_t(graph.follow(room,origin,piece.velocity));
}

void Roster::releaseShells(unsigned slot,unsigned hand)
{
    const auto &state=actors[slot].action;
    auto &game=session.game();
    const auto &gear=game.map().equipment(state.weapon(hand));
    const auto &weapon=game.map().viewModel(state.weapon(hand));
    const GunFrame frame(game.local().views[slot],session.motion(slot),local,
                         gear.primary,foreground.phase[slot],foreground.shake);
    const auto gun=frame.pose(hand,weapon.offset,foreground.recoil[slot][hand],state.reload[hand]);
    foreground.release[slot][hand]=pivotPose(gun,weapon.pivots[1].origin,0,45,0);
    foreground.ejected+=2;
}

// gunGfx compares the interpolated field of view at 0x2949fc. The
// reticle and carried weapon in another camera are independent draws.
static constexpr bool showFirstPersonGun(float fov) { return fov>=13.5f; }
static_assert(!showFirstPersonGun(5) && !showFirstPersonGun(8) &&
              !showFirstPersonGun(13.49f) && showFirstPersonGun(13.5f) &&
              showFirstPersonGun(14) && showFirstPersonGun(60));

// gunGfx draws the solid foreground before its transparent pass. Store
// only the two possible bursts and their transforms for this one viewport.
struct Roster::GunPass {
    Camera close{};
    Scene scene{};
    struct Burst {
        const Mesh *mesh=nullptr;
        const MeshLayer *layers=nullptr;
        Joint pose{};
    } bursts[2];
};

bool Roster::drawForeground(Commands &out,const Camera &camera,unsigned slot)
{
    const auto &a=actors[slot];
    if (!a.active) return true;
    const auto &state=a.action;
    if (!state.armed()) return !a.pose.strike.clip || drawPunch(out,camera,slot);
    if (!showFirstPersonGun(session.game().local().views[slot].fov)) {
        ++foreground.zoomHidden[slot];
        foreground.zoomPulses+=bool(state.muzzle.visible(time.level,time.elapsed));
        return true;
    }
    GunPass pass;
    if (!Lens{60,.015f,8}.project(pass.close,GameWindow::player(slot,local),
                                 {},{0,0,-1},{0,1,0})) return false;
    pass.close.viewport=camera.viewport;
    if (!pass.scene.prepare(&pass.close,1,nullptr,0,nullptr,nullptr,0)) return false;
    ++foreground.views;
    foreground.paired+=state.selected && state.leftChoice;
    if (state.selected && state.leftChoice && state.selected!=state.leftChoice) {
        // The hands may exchange at different ticks. Clear depth once so
        // the two different meshes can still occlude one another.
        const auto region=camera.viewport.raster();
        if (!clearDepth(out,region)) return false;
        foreground.clearPixels+=(region.right-region.left)*(region.bottom-region.top);
        if (!drawGuns(out,pass,slot,0,1,true) || !drawGuns(out,pass,slot,1,2,true)) return false;
    } else if (!drawGuns(out,pass,slot,state.selected ? 0 : 1,state.leftChoice ? 2 : 1,false)) return false;
    // The installer verifies that the flash is the only translucent
    // draw in a first-person weapon. Never retain a previous frame's pose.
    for (const auto &burst:pass.bursts) if (burst.mesh) {
        DrawSource source{burst.mesh,&burst.pose,&objects[slot].object.lightColors,
                          nullptr,nullptr,1,burst.layers,{}};
        if (!source.select(0) || !source.ranges[1]->count) return false;
        pass.scene.invalidateState();
        if (!pass.scene.replay(out,{&source,pass.close.viewport,0},1)) return false;
        ++foreground.alphaFlashes;
    }
    foreground.draws+=pass.scene.stats.draws;
    foreground.triangles+=pass.scene.stats.triangles;
    return true;
}

bool Roster::drawGuns(Commands &out,GunPass &pass,unsigned slot,
                      unsigned first,unsigned hands,bool mixed)
{
    const auto &a=actors[slot];
    const unsigned visible=a.action.weapon(first);
    auto &game=session.game();
    const Mesh *mesh=game.viewMesh(visible);
    const MeshLayer *layers=game.viewLayers(visible);
    if (!mesh || !layers) { ++foreground.missing; return false; }
    const auto &gear=game.map().equipment(visible);
    const auto &weapon=game.map().viewModel(visible);
    const auto offset=weapon.offset;
    if (weapon.slidePart>=0 && (unsigned(weapon.slidePart)>=mesh->partCount ||
        !layers[0].parts || !layers[0].parts[weapon.slidePart].count)) return false;
    const auto &view=game.local().views[slot];
    const auto &motion=session.motion(slot);
    const auto &close=pass.close;
    auto &scene=pass.scene;

    const Matrix basis=viewBasis(view);
    const GunFrame frame(view,motion,local,gear.primary,foreground.phase[slot],foreground.shake);
    Joint root{};
    root.lightDirections.rows[3]={0,0,0,1};
    DrawSource model{mesh,&root,&objects[slot].object.lightColors,nullptr,nullptr,1,layers,{}};
    if (!model.select(0)) return false;
    // A muzzle can be opaque. Its authored part, not its blend mode,
    // determines whether it disappears between shots.
    const unsigned flash=weapon.flashPart;
    if (flash>=mesh->partCount || (flash && (mesh->parts()[flash].count!=1 ||
        mesh->parts()[flash].first>=mesh->drawCount))) return false;
    const bool opaque=flash && !mesh->draws()[mesh->parts()[flash].first].layer;
    const bool drum=gear.primary==11;
    if ((opaque || drum) && !layers[0].parts) return false;
    const Visit visit{&model,close.viewport,0};
    if (hands>2) return false;
    Matrix poses[10]; // Two roots, each with three pivots and one flash.
    unsigned muzzle[2]{};
    unsigned poseCount=hands, rotation[2][3]{};
    if (weapon.articulated()) {
        if (!layers[0].parts) return false;
        for (const auto &p:weapon.pivots)
            if (p.part && (p.part>=mesh->partCount || !layers[0].parts[p.part].count)) return false;
    }
    float slides[2]{};
    const auto &body=game.gunBounds(visible,false);
    auto bounds=body;
    Matrix shells[4];
    unsigned shellCount=0;
    for (unsigned hand=first;hand<hands;++hand) {
        const auto &r=a.action.recoil[hand];
        auto reload=a.action.reload[hand];
        const float depth=a.action.change[hand].depth;
        reload.drop+=.4f*depth;
        reload.pitch+=60*depth;
        const auto &pose=foreground.recoil[slot][hand];
        if (weapon.slidePart>=0 && pose.slide!=r.slide) ++foreground.deferredSlides[hand];
        if (weapon.slidePart>=0 && std::abs(pose.slide)>.00001f) {
            slides[hand]=pose.slide;
            // The original and translated envelopes share the same basis.
            bounds.minZ=std::min(bounds.minZ,body.minZ+pose.slide);
            bounds.maxZ=std::max(bounds.maxZ,body.maxZ+pose.slide);
        }
        poses[hand]=frame.pose(hand,offset,pose,reload);
        foreground.peakKick[hand]=std::max(foreground.peakKick[hand],pose.kick);
        foreground.peakLift[hand]=std::max(foreground.peakLift[hand],-pose.pitch);
        foreground.peakDriftX[hand]=std::max(foreground.peakDriftX[hand],std::abs(pose.drift.x));
        foreground.peakDriftY[hand]=std::max(foreground.peakDriftY[hand],std::abs(pose.drift.y));
        if (flash) {
            const unsigned index=slot*2+hand,bit=1u<<index;
            const bool pulse=a.action.muzzle.visible(time.level,time.elapsed)&(1u<<hand);
            auto &sample=foreground.gunSample;
            if (!sample.choice && Display::needsGunSample(index,pulse)) {
                // Use this hand's actual transformed socket on both draws.
                const auto tip=seatShell(poses[hand],weapon.muzzle).rows[3];
                const auto &v=close.view;
                const auto *m=v.projectionView.rows;
                const auto clip=close.viewport.raster();
                if (-tip.z>.015f && clip.right-clip.left>=192 && clip.bottom-clip.top>=144) {
                    const int x=outputMode.column(int(v.bias.x+v.scale.x*m[0].x*tip.x/-tip.z));
                    const int y=outputMode.row(int(v.bias.y+v.scale.y*m[1].y*tip.y/-tip.z));
                    if (x>=clip.left && x<clip.right && y>=clip.top && y<clip.bottom)
                        sample={index,visible,x,y,std::clamp(x-96,clip.left,clip.right-192),
                                std::clamp(y-outputMode.row(72),clip.top,clip.bottom-144),pose.kick,pose.pitch,pose.slide};
                }
            }
            if (pulse) {
                muzzle[hand]=poseCount;
                poses[poseCount++]=pivotPose(poses[hand],weapon.muzzle,2,r.flashAngle,0);
                foreground.currentHands|=bit;
                foreground.repeatedHands+=bool(foreground.previousHands&bit);
                ++foreground.flashes;
                foreground.rotatedFlashes+=r.flashAngle!=0;
                foreground.opaqueFlashes+=opaque;
            } else ++foreground.hidden;
        }
        for (unsigned k=0;k<3;++k) {
            const auto &pivot=weapon.pivots[k];
            if (!pivot.part) continue;
            unsigned axis=k ? 0 : 2;
            float degrees=k ? pose.lever[k-1] : pose.spin;
            float travel=0;
            if (gear.primary==5) {
                axis=1;
                travel=slides[hand];
                degrees=travel*(k==1 ? -1080.f : 1080.f);
            } else if (gear.primary==24) {
                // updateShotgunReload uses a linear opening and cubic close.
                if (!reload.duration) continue;
                const float t=reload.elapsed;
                degrees=45*std::min(1.f,t/117.f);
                if (t>=1260) {
                    const float u=std::max(0.f,1-(t-1260)/117.f);
                    degrees=45*u*u*u;
                }
            }
            if (std::abs(degrees)<.0001f && !travel) continue;
            rotation[hand][k]=poseCount;
            poses[poseCount++]=pivotPose(poses[hand],pivot.origin,axis,degrees,travel);
        }
        if (gear.primary==24 && reload.duration) {
            const auto &shell=game.map().shotgunShell();
            const auto elapsed=reload.elapsed;
            // State 11 carries the released pair at constant velocity.
            // State 14 has empty chambers. State 12 creates a new pair.
            if (elapsed>=940 && elapsed<1180) continue;
            const bool loose=elapsed>=320 && elapsed<940;
            const auto &barrel=loose ? foreground.release[slot][hand] :
                               poses[rotation[hand][1] ? rotation[hand][1] : hand];
            for (auto seat:shell.seats) {
                auto &piece=shells[shellCount++];
                piece=seatShell(barrel,seat);
                if (loose) {
                    const float ticks=float((elapsed-320)/20);
                    piece.rows[3].y+=ticks*shell.velocityY;
                    piece.rows[3].z+=ticks*shell.velocityZ;
                }
            }
        }
    }
    if (shellCount && (!game.shellMesh() || !game.shellLayers())) return false;
    if (!mixed) {
        const auto full=close.viewport;
        Clip region{full.right,full.bottom,full.left,full.top};
        for (unsigned i=first;i<poseCount;++i) {
            const bool flashPose=i>=hands && (i==muzzle[0] || i==muzzle[1]);
            includePose(region,close,flashPose ? game.gunBounds(visible,true) : bounds,
                        poses[i],foreground.nearBoxes);
        }
        for (unsigned i=0;i<shellCount;++i)
            includePose(region,close,game.shellMesh()->bounds(),shells[i],foreground.nearBoxes);
        region=Clip{std::max(full.left,region.left),std::max(full.top,region.top),
                    std::min(full.right,region.right),std::min(full.bottom,region.bottom)}.raster();
        if (region.left<region.right && region.top<region.bottom) {
            if (!clearDepth(out,region)) return false;
            const auto viewport=full.raster();
            const int pixels=(region.right-region.left)*(region.bottom-region.top);
            foreground.clearPixels+=pixels;
            foreground.partialClears+=pixels<(viewport.right-viewport.left)*(viewport.bottom-viewport.top);
        }
    }
    for (unsigned hand=first;hand<hands;++hand) {
        root.world=poses[hand];
        for (unsigned i=0;i<3;++i)
            root.lightDirections.rows[i]=projectLights(root.world.rows[i],basis,a.lighting.sources.directions);
        scene.invalidateState();
        const auto &indices=rotation[hand];
        const bool rotating=indices[0] || indices[1] || indices[2];
        Joint burst=root;
        if (muzzle[hand]) burst.world=poses[muzzle[hand]];
        if (!slides[hand] && !rotating && !opaque && !drum) {
            if (!scene.replay(out,visit,0)) return false;
        } else {
            // A separate joint address makes the model constant change
            // visible to the scene state cache. Both share light directions.
            Joint moving=root;
            auto &t=moving.world.rows[3];
            const auto axis=root.world.rows[2];
            t.x+=axis.x*slides[hand];
            t.y+=axis.y*slides[hand];
            t.z+=axis.z*slides[hand];
            Joint rotated[3];
            for (unsigned k=0;k<3;++k) if (indices[k]) {
                auto &joint=rotated[k];
                joint.world=poses[indices[k]];
                joint.lightDirections.rows[3]={0,0,0,1};
                for (unsigned j=0;j<3;++j)
                    joint.lightDirections.rows[j]=projectLights(joint.world.rows[j],basis,a.lighting.sources.directions);
            }
            for (unsigned i=0;i<mesh->partCount;++i) {
                const auto &range=layers[0].parts[i];
                if (!range.count) continue;
                if (drum && i>=2 && i<=9 && !(a.action.recoil[hand].drum&(1u<<i))) {
                    ++foreground.drumHidden;
                    continue;
                }
                if (opaque && i==flash && !muzzle[hand]) continue;
                model.pose=i==unsigned(weapon.slidePart) ? &moving : &root;
                // Barrel children inherit the spindle transform. Reuse its
                // joint so successive parts share the same GPU constants.
                for (unsigned k=0;k<3;++k) if (indices[k]) {
                    const auto part=weapon.pivots[k].part;
                    if (i==part || mesh->parts()[i].parent==int(part)) model.pose=&rotated[k];
                }
                if (opaque && i==flash) model.pose=&burst;
                model.ranges[0]=&range;
                if (!scene.replay(out,visit,0)) return false;
            }
            model.pose=&root;
            model.ranges[0]=&layers[0].whole;
            foreground.slidingHands+=slides[hand]!=0;
            foreground.rotatingHands+=rotating;
            foreground.openBarrels+=rotating && gear.primary==24;
        }
        if (muzzle[hand] && !opaque) pass.bursts[hand]={mesh,layers,burst};
    }
    if (shellCount) {
        DrawSource shell{game.shellMesh(),&root,model.colors,nullptr,nullptr,1,game.shellLayers(),{}};
        if (!shell.select(0)) return false;
        const Visit cartridge{&shell,close.viewport,0};
        for (unsigned i=0;i<shellCount;++i) {
            root.world=shells[i];
            for (unsigned j=0;j<3;++j)
                root.lightDirections.rows[j]=projectLights(root.world.rows[j],basis,a.lighting.sources.directions);
            scene.invalidateState();
            if (!scene.replay(out,cartridge,0) || !scene.replay(out,cartridge,1)) return false;
            ++foreground.shellDraws;
        }
    }
    return true;
}
}
