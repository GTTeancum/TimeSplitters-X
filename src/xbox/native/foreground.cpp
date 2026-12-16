#include "roster.h"
#include <pbkit/pbkit.h>
#include <cmath>

namespace tsx {
namespace {
constexpr float radians=.017453292519943295f;

// Effects finish with world depth. Keep their color and give the close
// geometry its own depth range without touching another player's window.
bool clearDepth(Commands &out,Clip clip)
{
    if (!out.reserve(7)) return false;
    const unsigned channel=uint32_t(SUBCH_3D)<<13;
    *out.cursor++=(2u<<18)|channel|NV097_SET_CLEAR_RECT_HORIZONTAL;
    *out.cursor++=unsigned(clip.left)|(unsigned(clip.right-1)<<16);
    *out.cursor++=unsigned(clip.top)|(unsigned(clip.bottom-1)<<16);
    *out.cursor++=(3u<<18)|channel|NV097_SET_ZSTENCIL_CLEAR_VALUE;
    *out.cursor++=0;
    *out.cursor++=0;
    *out.cursor++=1; // Z only
    return true;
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

bool Roster::drawForeground(Commands &out,const Camera &camera,unsigned slot)
{
    const auto &a=actors[slot];
    const auto &inv=equipment(slot);
    if (!a.active || !inv.selected) return true;
    auto &game=session.game();
    const Mesh *mesh=game.viewMesh(inv.selected);
    if (!mesh) { ++foreground.missing; return false; }
    const auto &gear=game.map().equipment(inv.selected);
    const auto offset=game.map().viewModel(inv.selected).offset;
    const auto &view=game.local().views[slot];
    const auto &motion=session.motion(slot);
    const unsigned hands=inv.leftAvailable ? gear.hands : 1;
    Camera close{};
    if (!Lens{60,.015f,8}.project(close,GameWindow::player(slot,local),
                                 {},{0,0,-1},{0,1,0})) return false;
    close.viewport=camera.viewport;
    Scene scene{};
    if (!scene.prepare(&close,1,nullptr,0,nullptr,nullptr,0) ||
        !clearDepth(out,close.viewport)) return false;

    const float yaw=(view.yaw+view.yawOffset)*radians;
    const float pitch=(view.pitch+view.pitchOffset)*radians;
    const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
    const Matrix basis{{{-cy,0,sy,0},{-sy*sp,cp,-cy*sp,0},{-sy*cp,-sp,-cy*cp,0},{0,0,0,1}}};
    const float phase=foreground.phase[slot]*360*radians;
    const auto velocity=motion.momentum;
    const float swing=.1f*std::sqrt(velocity.x*velocity.x+velocity.z*velocity.z);
    const float shiftX=swing*std::sin(phase);
    const float shiftY=swing*std::sin(2*phase+45*radians);
    const bool reduced=(gear.primary>=14 && gear.primary<=18) || gear.primary==25;
    const float gain=(reduced ? .2f : 1.f)*view.fov*.5f*radians;
    const float turn=180*radians-motion.reticleX*gain*(local==2 ? 2 : 1);
    const float tilt=motion.reticleY*gain;
    const float c=std::cos(turn),s=std::sin(turn),u=std::cos(tilt),v=std::sin(tilt);
    Joint root{};
    root.world={{{c,0,-s,0},{s*v,u,c*v,0},{s*u,-v,c*u,0},{0,0,0,1}}};
    for (unsigned i=0;i<3;++i)
        root.lightDirections.rows[i]=projectLights(root.world.rows[i],basis,a.lighting.directions);
    root.lightDirections.rows[3]={0,0,0,1};
    Instance model{};
    model.mesh=mesh;
    model.jointCount=mesh->jointCount;
    model.lightColors=objects[slot].object.lightColors;
    Joint pose[16];
    for (unsigned hand=0;hand<hands;++hand) {
        root.world.rows[3]={(hand ? -offset.x : offset.x)+shiftX,offset.y+shiftY,offset.z,1};
        for (unsigned i=0;i<mesh->jointCount;++i) pose[i]=root;
        scene.invalidateState();
        const Visit visit{&model,pose,close.viewport,0};
        for (unsigned layer=0;layer<2;++layer) {
            const Pass pass=levelPass(layer);
            for (unsigned part=0;part<mesh->partCount;++part) {
                const auto &p=mesh->parts()[part];
                for (unsigned j=0;j<p.count;++j) {
                    if (mesh->draws()[p.first+j].layer!=layer) continue;
                    if (!scene.submit(out,game.environment().art(),pass,visit,part,j)) return false;
                }
            }
        }
    }
    ++foreground.views;
    foreground.paired+=hands==2;
    foreground.draws+=scene.stats.draws;
    foreground.triangles+=scene.stats.triangles;
    return true;
}
}
