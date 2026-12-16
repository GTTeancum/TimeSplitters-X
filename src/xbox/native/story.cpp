#include "roster.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cfloat>

namespace tsx {
bool loadStoryCast(unsigned level,unsigned difficulty,Participant *members,unsigned &count)
{
    static_assert(sizeof(StoryPost)==28);
    if (!members || !count || count>2 || difficulty>2) return false;
    char path[48];
    std::snprintf(path,sizeof path,"D:\\levels\\s%u.xen",level);
    std::unique_ptr<std::FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
    struct Header { char magic[4]; uint16_t level, size; } h;
    if (!f || std::fread(&h,sizeof h,1,f.get())!=1 || std::memcmp(h.magic,"XEN1",4) ||
        h.level!=level || !h.size || h.size>108-count) return false;
    for (unsigned i=0;i<h.size;++i) {
        StoryPost post;
        if (std::fread(&post,sizeof post,1,f.get())!=1 || post.ordinal!=i ||
            post.character>=80 || post.choice>32 || post.role>StoryPost::Window ||
            post.length>8 || (post.role==StoryPost::Patrol)!=(post.length!=0) ||
            post.difficulties>7 || post.awake>1) return false;
        if (!(post.difficulties&(1u<<difficulty))) continue;
        auto &p=members[count++];
        p={};
        p.post=post;
        p.team=2;
        p.character=post.character;
        p.startReference=post.start;
        p.startingChoice=post.choice;
        p.skill=difficulty+1;
    }
    return true;
}

void Roster::storyDecision(unsigned slot)
{
    auto &a=actors[slot];
    const auto &post=a.settings.post;
    auto &game=session.game();
    const bool ambush=post.role==StoryPost::Left || post.role==StoryPost::Right ||
                      post.role==StoryPost::WallLeft || post.role==StoryPost::WallRight;
    Point eye=a.feet;
    eye.y+=1.5f;
    unsigned selected=~0u;
    float nearest=FLT_MAX;
    const bool alerted=a.hits || a.storyTarget<local;
    bool byTrigger=false;
    for (unsigned i=0;i<local;++i) {
        if (!actors[i].active) continue;
        const Point player=game.local().views[i].eye;
        const float x=player.x-eye.x,y=player.y-eye.y,z=player.z-eye.z;
        const float square=x*x+y*y+z*z;
        const bool triggered=post.trigger!=65535 && session.waypoint(i)==post.trigger;
        if (!alerted && ambush && !triggered && square>=16.f) continue;
        if (!alerted && !ambush && !triggered && !post.awake) {
            const float yaw=a.yaw*0.01745329252f;
            if (square>=16.f && x*std::sin(yaw)+z*std::cos(yaw)<=0) continue;
        }
        if (square>=nearest) continue;
        if (!triggered && !(ambush && square<16.f) &&
            game.environment().collision().blocked(eye,player,56)) continue;
        nearest=square;
        selected=i;
        byTrigger=triggered;
    }
    if (selected<local) {
        if (a.storyTarget!=selected) ++a.choices;
        if (!a.alerted) a.triggered=byTrigger;
        a.alerted=true;
        a.storyTarget=selected;
    }
    else if (a.storyTarget<local && !actors[a.storyTarget].active) a.storyTarget=~0u;
    a.holdPost=false;
    if (a.storyTarget<local) {
        a.holdPost=post.role==StoryPost::Sentry || post.role==StoryPost::Window ||
                   post.role==StoryPost::Crouch || nearest<4.f;
        a.goal={Destination::Actor,a.storyTarget};
        return;
    }
    if (post.length) {
        a.patrolled=true;
        if (session.waypoint(slot)==post.route[a.patrolStep])
            a.patrolStep=(a.patrolStep+1)%post.length;
        a.goal={Destination::Waypoint,post.route[a.patrolStep],{},false};
    } else a.goal={};
}
}
