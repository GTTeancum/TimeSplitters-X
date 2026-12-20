#include "camera.h"
#include <algorithm>
#include <cmath>

namespace tsx {
namespace {
constexpr float pi = 3.14159265358979323846f;
constexpr float rowsToPixels = 480.f/224.f;
constexpr float pixelAspect = 0.46666666865348816f;
constexpr float depthUnit = 256.f;
float radians(float degrees) { return degrees*pi/180.f; }
Point subtract(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
float dot(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Point cross(Point a, Point b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
bool unit(Point &a)
{
    const float n = dot(a,a);
    if (!(n>0) || !std::isfinite(n)) return false;
    const float s = 1.f/std::sqrt(n);
    a = {a.x*s,a.y*s,a.z*s};
    return true;
}
int edge(int row)
{
    // The first output pixel whose centre lies on or after this edge.
    return (2*row*480+223)/448;
}
}

GameWindow GameWindow::player(unsigned slot, unsigned players)
{
    if (slot>=players || players>4) return {};
    if (players==1) return {0,0,640,224};
    const bool lower = players==2 ? slot==1 : (slot & 2)!=0;
    const bool rightSide = players>2 && (slot & 1);
    return {rightSide ? 322 : 0, lower ? 113 : 0,
            players==2 || rightSide ? 640 : 318, lower ? 224 : 112};
}

GameWindow GameWindow::menu(unsigned slot, unsigned players, bool header)
{
    if (slot>=players || players>4) return {};
    const int y = header ? 32 : 0;
    if (players==1) return {0,y,640,224};
    const int x = slot & 1 ? 322 : 0;
    if (players==2) return {x,y,x+321,224};
    const int half = (224-y)/2;
    const bool lower = (slot & 2)!=0;
    const int start = lower ? y+half+1 : y;
    return {x,start,x+(x ? 320 : 318),start+half+int(lower)};
}

float GameWindow::aspect() const
{
    return (right-left)*pixelAspect/(bottom-top);
}

PlayerView::SightPlane PlayerView::sightPlane(GameWindow window) const
{
    const float y=GameWindow::sightRange*std::tan(radians(fov)*.5f);
    return {y*window.aspect()*(outputMode.x/outputMode.y),y};
}

Clip GameWindow::pixels() const
{
    return {std::clamp(left,0,640),edge(std::clamp(top,0,224)),
            std::clamp(right,0,640),edge(std::clamp(bottom,0,224))};
}
float GameWindow::screenY(float row) const { return (top+row)*rowsToPixels; }

void PlayerView::advanceZoom(float gameTicks)
{
    const float step = 2.f*std::max(0.f,gameTicks);
    fov += std::clamp(targetFov-fov,-step,step);
}

Point PlayerView::direction() const
{
    const float heading = radians(yaw+yawOffset), tilt = radians(pitch+pitchOffset);
    const float horizontal = std::cos(tilt);
    return {horizontal*std::sin(heading),std::sin(tilt),horizontal*std::cos(heading)};
}

bool Lens::project(Camera &out, GameWindow window, Point eye, Point target, Point up) const
{
    const int width = window.right-window.left, height = window.bottom-window.top;
    if (width<2 || height<2) return false;
    return projectWindow(out,window,window.pixels(),window.aspect(),
                         radians(verticalDegrees),eye,target,up);
}

bool Lens::preview(Camera &out, unsigned slot, unsigned players, bool header,
                   Point eye, Point target, Point up)
{
    if (slot>=players || players>4) return false;
    const auto panel = GameWindow::menu(slot,players,header);
    if (players!=2) return Lens{}.project(out,panel,eye,target,up);
    // Two character previews use oversize projections. Keep the raster
    // bounds distinct from the projection so the title strip stays clear.
    const int x = slot ? 80 : -240;
    const GameWindow projection{x,-28,x+801,253};
    return Lens{}.projectWindow(out,projection,panel.pixels(),4.f/3.f,1.388584017753601f,
                                eye,target,up);
}

bool Lens::projectWindow(Camera &out, GameWindow window, Clip clip, float aspect,
                         float verticalRadians, Point eye, Point target, Point up) const
{
    const int width = window.right-window.left, height = window.bottom-window.top;
    if (clip.left>=clip.right || clip.top>=clip.bottom || !(verticalRadians>0 && verticalRadians<pi) ||
        !(nearPlane>0 && nearPlane<farPlane) || !std::isfinite(farPlane)) return false;
    Point back = subtract(eye,target);
    if (!unit(back)) return false;
    Point right = cross(up,back);
    if (!unit(right)) return false;
    up = cross(back,right);
    if (!unit(up)) return false;

    const float angle = verticalRadians*0.5f;
    const float sy = std::cos(angle)/std::sin(angle);
    const float sx = sy/aspect*(outputMode.y/outputMode.x);
    const float z = -(nearPlane+farPlane)/(farPlane-nearPlane);
    const float offset = -(2*nearPlane*farPlane)/(farPlane-nearPlane);
    const float tx = -dot(right,eye), ty = -dot(up,eye), tz = -dot(back,eye);
    auto *m = out.view.projectionView.rows;
    m[0] = {right.x*sx,up.x*sy,back.x*z,-back.x};
    m[1] = {right.y*sx,up.y*sy,back.y*z,-back.y};
    m[2] = {right.z*sx,up.z*sy,back.z*z,-back.z};
    m[3] = {tx*sx,ty*sy,tz*z+offset,-tz};
    const float halfX = float(width/2), halfY = float(height/2);
    out.view.scale = {halfX,-halfY*rowsToPixels,-32767.f*depthUnit,0};
    out.view.bias = {window.left+halfX,window.screenY(halfY),32768.f*depthUnit,0};
    out.viewport = clip;

    // Extract inward-facing planes from the same homogeneous transform
    // used by portal projection and the GPU. Box rejection needs only sign.
    for (unsigned i=0; i<6; ++i) {
        auto component = [i](Float4 row) {
            const float v = i<2 ? row.x : i<4 ? row.y : row.z;
            return i&1 ? row.w-v : row.w+v;
        };
        out.planes[i] = {component(m[0]),component(m[1]),component(m[2]),component(m[3])};
    }
    return true;
}

bool ViewSet::prepare(const Rooms &rooms, const PlayerView *players, unsigned number)
{
    count = 0;
    if (!players || !number || number>4 || !rooms.size()) return false;
    for (unsigned i=0; i<number; ++i) {
        const auto &p = players[i];
        const auto dir = p.direction();
        const Point target{p.eye.x+dir.x,p.eye.y+dir.y,p.eye.z+dir.z};
        if (!Lens{p.fov}.project(cameras[i],GameWindow::player(i,number),
                                 p.eye,target,{0,1,0})) return false;
        const unsigned room = rooms.follow(p.room ? p.room : 1,p.feet,subtract(p.eye,p.feet));
        if (!room) return false;
        origins[i] = {p.eye,room};
    }
    count = number;
    return true;
}
}
