#include "mapmaker.h"
#include "map_routes.h"
#include "controls.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <nxdk/mount.h>
#include "save_slot.h"

namespace tsx {
namespace {
constexpr char path[]="D:\\levels\\maps.xmm";
using File=std::unique_ptr<std::FILE,decltype(&std::fclose)>;
}

bool MapMaker::readItems()
{
    File file(std::fopen("D:\\levels\\mapitems.xmi","rb"),std::fclose);
    char magic[4];
    static_assert(sizeof(ItemType)==36 && sizeof(Tune)==28 && sizeof(Marker)==20);
    if (!file || std::fread(magic,4,1,file.get())!=1 || std::memcmp(magic,"XMI1",4) ||
        std::fread(limits,sizeof limits,1,file.get())!=1 ||
        std::fread(kinds,sizeof kinds,1,file.get())!=1 ||
        std::fread(themes,sizeof themes,1,file.get())!=1 ||
        std::fread(tunes,sizeof tunes,1,file.get())!=1) return false;
    for (const auto &k:kinds) if (k.group>=10 || k.name[23]) return false;
    for (const auto &t:themes) if (t[23]) return false;
    for (const auto &t:tunes) if (t.id>27 || t.name[23]) return false;
    unsigned total=0;
    for (auto &set:points) for (auto &list:set) {
        unsigned n;
        if (std::fread(&n,4,1,file.get())!=1 || !n || n>64 || total+n>2048 ||
            std::fread(markers+total,sizeof(Marker),n,file.get())!=n) return false;
        list={markers+total,n};
        for (unsigned i=0;i<n;++i) {
            const auto &p=list.data[i];
            if (p.ref>65535 || !(p.x>=0 && p.x<=45 && p.z>=0 && p.z<=45 &&
                                p.y>=-1.f && p.y<11.5f && p.yaw>=-360 && p.yaw<=360)) return false;
        }
        total+=n;
    }
    return std::fgetc(file.get())==EOF && !std::ferror(file.get());
}

int MapMaker::itemAt(const Tile &tile,unsigned ref) const
{
    for (unsigned i=tile.start;i<tile.start+tile.count;++i)
        if (active.items[i].location==ref) return int(i);
    return -1;
}

bool MapMaker::supports(const Layout &m,unsigned theme) const
{
    if (theme>=5) return false;
    unsigned totals[10]{};
    for (unsigned i=0;i<m.info.count;++i) {
        const auto &tile=m.tiles[i];
        const auto &list=points[theme][tile.type];
        uint64_t used=0;
        for (unsigned j=tile.start;j<tile.start+tile.count;++j) {
            const auto &item=m.items[j];
            if (unsigned(item.kind)>=20) return false;
            const auto group=kinds[item.kind].group;
            if (++totals[group]>limits[group]) return false;
            unsigned n=0;
            while (n<list.count && list.data[n].ref!=item.location) ++n;
            if (n==list.count || (used&(1ull<<n))) return false;
            used|=1ull<<n;
        }
    }
    return true;
}

bool MapMaker::groupSpace(unsigned group,int exclude,const Tile *copy) const
{
    unsigned total=0;
    for (unsigned i=0;i<active.info.items;++i)
        if (int(i)!=exclude && kinds[active.items[i].kind].group==group) ++total;
    if (!copy) return total<limits[group];
    for (unsigned i=copy->start;i<copy->start+copy->count;++i)
        if (kinds[active.items[i].kind].group==group) ++total;
    return total<=limits[group];
}

void MapMaker::editItem(unsigned keys)
{
    auto &tile=active.tiles[source];
    const auto &list=points[active.info.theme][tile.type];
    if (keys&(Left|Right)) marker=(marker+(keys&Left ? list.count-1 : 1))%list.count;
    const auto &point=list.data[marker];
    floor=tile.y+int((point.y+.5f)/4);
    const int old=itemAt(tile,point.ref);
    if (keys&(Left|Right)) kind=old<0 ? 0 : active.items[old].kind;
    if (keys&(Up|Down)) kind=(kind+(keys&Up ? 19 : 1))%20;
    if (!(keys&(A|White))) return;
    auto &m=active.info;
    const bool clear=keys&White;
    if ((clear && old<0) || (!clear && old>=0 && active.items[old].kind==int(kind))) return;
    if (!clear && !groupSpace(kinds[kind].group,old,nullptr)) {
        notice="Item group full";
        return;
    }
    if (old<0 && (cost(active)>=5000 || 204+36*m.count+4*(m.items+1)>8188)) {
        notice="Map full";
        return;
    }
    backup();
    if (clear) {
        std::memmove(active.items+old,active.items+old+1,(m.items-old-1)*sizeof(Item));
        --tile.count;
        --m.items;
        for (unsigned i=source+1;i<m.count;++i) --active.tiles[i].start;
    } else if (old>=0) active.items[old].kind=kind;
    else {
        const unsigned pos=tile.start+tile.count;
        std::memmove(active.items+pos+1,active.items+pos,(m.items-pos)*sizeof(Item));
        active.items[pos]={int16_t(kind),uint16_t(point.ref)};
        ++tile.count;
        ++m.items;
        for (unsigned i=source+1;i<m.count;++i) ++active.tiles[i].start;
    }
    m.modes=modes(active);
    notice=clear ? "Item removed" : "Item placed";
}

void MapMaker::settings(unsigned keys)
{
    if (keys&(Up|Down)) field=(field+(keys&Up ? 3 : 1))%4;
    if (field>=2 && !(keys&StartButton)) {
        if (keys&A) {
            std::snprintf(draft,sizeof draft,"%s",field==2 ? pending.name : pending.description);
            lower=false;
            key=0;
            mode=Text;
        }
        return;
    }
    if (field<2 && (keys&(Left|Right))) {
        if (!field) theme=(theme+(keys&Left ? 4 : 1))%5;
        else tune=(tune+(keys&Left ? 23 : 1))%24;
    }
    if (!(keys&(A|StartButton))) return;
    if (!supports(active,theme)) {
        notice="Tile set lacks an occupied item point";
        return;
    }
    pending.theme=theme;
    pending.tune=tunes[tune].id;
    if (std::memcmp(&pending,&active.info,sizeof pending)) {
        backup();
        active.info=pending;
    }
    mode=Edit;
}

namespace {
constexpr bool appendKey(char *text,unsigned n,unsigned capacity,char c)
{
    if (n+1>=capacity) return false;
    text[n]=c;
    text[n+1]=0;
    return true;
}
static_assert([] {
    char text[128]{};
    for (unsigned size : {32u,128u}) {
        for (unsigned i=0;i<size-1;++i)
            if (!appendKey(text,i,size,'x')) return false;
        if (appendKey(text,size-1,size,'x') || text[size-1]) return false;
    }
    return true;
}());
}

void MapMaker::editText(unsigned buttons)
{
    if (buttons&(Y|B|BackButton)) { mode=Settings; return; }
    TextKeys::move(key,buttons);
    const unsigned selected=TextKeys::command(key);
    unsigned n=std::strlen(draft);
    if ((buttons&X) || ((buttons&A) && selected==51)) {
        if (n) draft[n-1]=0;
        return;
    }
    if (!(buttons&A)) return;
    if (selected==44) { lower=!lower; return; }
    const bool name=field==2;
    const unsigned size=name ? sizeof pending.name : sizeof pending.description;
    if (selected!=53) {
        if (!appendKey(draft,n,size,selected==47 ? ' ' : TextKeys::keys[lower][selected]))
            notice=name ? "Name too long" : "Description too long";
        return;
    }
    n=TextKeys::trim(draft,n);
    if (!n) { mode=Settings; return; }
    char *dest=name ? pending.name : pending.description;
    std::memset(dest,0,size);
    std::memcpy(dest,draft,n);
    mode=Settings;
}

const char *MapMaker::lightName() const
{
    constexpr const char *names[]={
        "Steady","Dim","Steady","Steady","Flicker 4%","Flicker 20%","Flicker 70%",
        "Steady","Flash Slow","Flash Medium","Flash Fast","Steady",
        "Pulse Slow","Pulse Medium","Pulse Fast"
    };
    return names[pulse];
}

void MapMaker::light(unsigned keys)
{
    if (keys&(Up|Down)) field=(field+(keys&Up ? 4 : 1))%5;
    if ((keys&(Left|Right)) && field==3) {
        do pulse=(pulse+(keys&Left ? 14 : 1))%15;
        while (pulse==2 || pulse==3 || pulse==7 || pulse==11);
    } else if ((keys&(Left|Right)) && field==4) {
        phase=(phase+(keys&Left ? 11 : 1))%12;
    } else if (keys&(Left|Right)) {
        const unsigned shift=24-field*8;
        const int component=(color>>shift)&127;
        const int value=std::clamp(component+(keys&Left ? -8 : 8),0,127);
        color=(color&~(255u<<shift))|(unsigned(value)<<shift);
    }
    if (!(keys&A)) return;
    auto &tile=active.tiles[source];
    if (tile.light!=color || tile.pulse!=pulse || tile.phase!=phase) {
        backup();
        tile.light=color;
        tile.pulse=pulse;
        tile.phase=phase;
    }
    mode=Edit;
}

bool MapMaker::open()
{
    if (!readItems()) return false;
    static_assert(sizeof(Shape)==246 && sizeof(Header)==172 && sizeof(Tile)==16 && sizeof(Item)==4);
    File file(std::fopen(path,"rb"),std::fclose);
    uint32_t prefix[3];
    if (!file || std::fread(prefix,sizeof prefix,1,file.get())!=1 ||
        std::memcmp(prefix,"XMM2",4) || prefix[1]!=21 || prefix[2]!=10 ||
        std::fread(costs,sizeof costs,1,file.get())!=1 ||
        std::fread(shapes,sizeof shapes,1,file.get())!=1) return false;
    for (auto &type:shapes) for (const auto &s:type)
        if (!s.width || s.width>9 || !s.depth || s.depth>9 || !s.height || s.height>3)
            return false;
    for (unsigned i=0;i<10;++i) {
        auto &m=maps[i];
        if (std::fread(&m,sizeof m,1,file.get())!=1 || !m.name[0] || m.name[31] ||
            m.description[127] || !m.count || m.count>220 || m.items>2048) return false;
        offsets[i]=std::ftell(file.get());
        if (offsets[i]<0 || std::fseek(file.get(),m.count*sizeof(Tile)+m.items*sizeof(Item),SEEK_CUR))
            return false;
    }
    file.reset();
    for (unsigned i=0;i<10;++i) {
        occupied[i]=readSlot(i,scratch,generations[i],&writable[i]);
    }
    return load(0);
}

bool MapMaker::load(unsigned index)
{
    if (index>=20) return false;
    if (index>=10) {
        unsigned generation=0;
        if (!readSlot(index-10,scratch,generation,&writable[index-10])) return false;
        generations[index-10]=generation;
        slot=index-10;
    } else {
        const auto &m=maps[index];
        File file(std::fopen(path,"rb"),std::fclose);
        scratch.info=m;
        if (!file || std::fseek(file.get(),offsets[index],SEEK_SET) ||
            std::fread(scratch.tiles,sizeof(Tile),m.count,file.get())!=m.count ||
            std::fread(scratch.items,sizeof(Item),m.items,file.get())!=m.items ||
            !validate(scratch)) return false;
        slot=0;
        while (slot<10 && (occupied[slot] || !writable[slot])) ++slot;
        if (slot==10) {
            slot=9;
            while (slot && !writable[slot]) --slot;
        }
    }
    active=scratch;
    selected=index;
    dirty=canUndo=false;
    notice=nullptr;
    mode=Browse;
    bounds();
    floor=std::clamp(0,lowest,highest);
    const auto &m=active.info;
    char line[144];
    const int n=std::snprintf(line,sizeof line,
        "[TS:mapmaker] map=%u tiles=%u items=%u theme=%u music=%u floors=%d..%d cost=%u\n",
        index+1,m.count,m.items,m.theme,m.tune,lowest,highest,cost(active));
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}

namespace {
bool covers(const MapMaker::Shape &s,const MapMaker::Tile &t,int x,int y,int z)
{
    x-=t.x;
    y-=t.y;
    z-=t.z;
    return unsigned(x)<s.width && unsigned(y)<s.height && unsigned(z)<s.depth &&
           s.cells[(y*s.depth+z)*s.width+x];
}

void savePath(char *name,unsigned slot,unsigned generation)
{
    std::snprintf(name,64,"E:\\UDATA\\54530001\\map%u%u.dat",slot,generation&1);
}

uint32_t digest(const MapMaker::Layout &m,unsigned generation)
{
    uint32_t value=2166136261u^generation;
    auto add=[&](const void *data,unsigned n) {
        const auto *p=static_cast<const uint8_t *>(data);
        for (unsigned i=0;i<n;++i) value=(value^p[i])*16777619u;
    };
    add(&m.info,sizeof m.info);
    add(m.tiles,sizeof(m.tiles[0])*m.info.count);
    add(m.items,sizeof(m.items[0])*m.info.items);
    return value;
}
}

unsigned MapMaker::modes(const Layout &m)
{
    // mmCheckGameModes pairs team starts with their base markers.
    unsigned count[16]{};
    for (unsigned i=0;i<m.info.items;++i) {
        const unsigned kind=m.items[i].kind;
        if (kind<16) ++count[kind];
    }
    unsigned teams=0;
    for (unsigned i=1;i<=4;++i) teams+=count[i] && count[i+4];
    return 4u | (count[14]==1 ? 1u : 0u) | (teams>=2 ? 2u : 0u) |
           (teams>=2 && count[15] ? 16u : 0u);
}

unsigned MapMaker::cost(const Layout &m) const
{
    unsigned total=m.info.items;
    for (unsigned i=0;i<m.info.count;++i) total+=costs[m.tiles[i].type];
    return total;
}

int MapMaker::hit(int x,int y,int z) const
{
    for (unsigned i=0;i<active.info.count;++i) {
        const auto &t=active.tiles[i];
        if (covers(shapes[t.type][t.rotation],t,x,y,z)) return int(i);
    }
    return -1;
}

bool MapMaker::fits(const Layout &m,const Tile &t,int skip) const
{
    if (t.type>=21 || t.rotation>=4) return false;
    const auto &s=shapes[t.type][t.rotation];
    if (t.x < -20 || t.z < -20 || t.x+s.width>20 || t.z+s.depth>20 ||
        t.y < -3 || t.y+s.height>4) return false;
    for (unsigned i=0;i<m.info.count;++i) {
        if (int(i)==skip) continue;
        const auto &other=m.tiles[i];
        const auto &o=shapes[other.type][other.rotation];
        if (other.x>=t.x+s.width || other.z>=t.z+s.depth || other.y>=t.y+s.height ||
            t.x>=other.x+o.width || t.z>=other.z+o.depth || t.y>=other.y+o.height) continue;
        for (int y=t.y;y<t.y+s.height;++y)
            for (int z=t.z;z<t.z+s.depth;++z)
                for (int x=t.x;x<t.x+s.width;++x)
                    if (covers(s,t,x,y,z) && covers(o,other,x,y,z)) return false;
    }
    return true;
}

bool MapMaker::validate(const Layout &m) const
{
    const auto &info=m.info;
    if (!info.count || !info.name[0] || info.name[31] || info.description[127] ||
        info.count>220 || info.items>2048 || 204+36*info.count+4*info.items>8188) return false;
    for (const char *c=info.name;*c;++c) if (*c<32 || *c>126) return false;
    for (const char *c=info.description;*c;++c) if (*c<32 || *c>126) return false;
    unsigned seen=0;
    for (unsigned i=0;i<info.count;++i) {
        const auto &t=m.tiles[i];
        if (t.type>=21 || t.rotation>=4 || t.pulse>14 || t.phase>11 || t.start!=seen) return false;
        seen+=t.count;
    }
    if (seen!=info.items || cost(m)>5000 || info.modes!=modes(m) || !supports(m,info.theme)) return false;
    bool music=false;
    for (const auto &entry:tunes) music|=entry.id==info.tune;
    if (!music) return false;
    for (unsigned i=0;i<info.count;++i)
        if (!fits(m,m.tiles[i],int(i))) return false;
    return true;
}

void MapMaker::bounds()
{
    active.info.modes=modes(active);
    lowest=left=top=256;
    highest=right=bottom=-256;
    for (unsigned i=0;i<active.info.count;++i) {
        const auto &t=active.tiles[i];
        const auto &s=shapes[t.type][t.rotation];
        lowest=std::min(lowest,int(t.y));
        highest=std::max(highest,t.y+s.height-1);
        left=std::min(left,int(t.x));
        right=std::max(right,t.x+s.width);
        top=std::min(top,int(t.z));
        bottom=std::max(bottom,t.z+s.depth);
    }
    if (!active.info.count) {
        lowest=highest=0;
        left=top=-4;
        right=bottom=4;
    }
}

bool MapMaker::readSlot(unsigned index,Layout &dest,unsigned &generation,bool *canWrite)
{
    SaveScan scan;
    if (canWrite) *canWrite=false;
    generation=0;
    if (!nxIsDriveMounted('E') || index>=10) return false;
    // Reuse the inactive layout while browsing. The live edit and its
    // undo snapshot must both survive a failed save.
    std::unique_ptr<Layout> candidate;
    for (unsigned copy=0;copy<2;++copy) {
        char name[64];
        savePath(name,index,copy);
        SaveScan::Reader input(scan,name);
        uint32_t header[3];
        if (!input.read(header,sizeof header)) continue;
        if (header[0]!=0x31534d58 || (header[1]&1)!=copy || header[1]<=generation) continue;
        if (!candidate) candidate.reset(new(std::nothrow) Layout{});
        if (!candidate) return false;
        auto &m=*candidate;
        if (!input.read(&m.info,sizeof m.info) ||
            m.info.count>220 || m.info.items>2048 ||
            !input.read(m.tiles,sizeof(Tile)*m.info.count) ||
            !input.read(m.items,sizeof(Item)*m.info.items) || input.left ||
            header[2]!=digest(m,header[1]) || !validate(m)) continue;
        dest=m;
        generation=header[1];
    }
    if (canWrite) *canWrite=scan.writable(generation!=0);
    return generation!=0;
}

// The confirmation prompt used the browser's view of the slot.
static constexpr bool allowMapWrite(bool readable,bool occupied,bool existing)
{
    return readable && existing==occupied;
}
static_assert(allowMapWrite(true,false,false) && allowMapWrite(true,true,true) &&
              !allowMapWrite(true,false,true) && !allowMapWrite(true,true,false) &&
              !allowMapWrite(false,false,false) && !allowMapWrite(false,true,true));

bool MapMaker::save()
{
    if (!nxIsDriveMounted('E') || !validate(active)) return false;
    if (slot>=10 || !writable[slot]) {
        notice="Slot unavailable. Choose another";
        return false;
    }
    unsigned generation=0;
    bool canWrite=false;
    const bool existing=readSlot(slot,scratch,generation,&canWrite);
    if (!allowMapWrite(canWrite,occupied[slot],existing) || generation!=generations[slot]) {
        notice="Slot changed or unavailable";
        return false;
    }
    if (!++generation) return false;
    const auto &m=active.info;
    const uint32_t header[]={0x31534d58,generation,digest(active,generation)};
    const unsigned tiles=sizeof(Tile)*m.count, items=sizeof(Item)*m.items;
    const unsigned length=sizeof header+sizeof m+tiles+items;
    std::unique_ptr<uint8_t[]> record(new(std::nothrow) uint8_t[length]);
    if (!record) return false;
    auto *dest=record.get();
    std::memcpy(dest,header,sizeof header);
    std::memcpy(dest+sizeof header,&m,sizeof m);
    dest+=sizeof header+sizeof m;
    std::memcpy(dest,active.tiles,tiles);
    std::memcpy(dest+tiles,active.items,items);
    char name[64];
    savePath(name,slot,generation);
    if (!writeSaveBytes(name,record.get(),length)) return false;
    record.reset();
    unsigned check=0;
    if (!readSlot(slot,scratch,check) || generation!=check || digest(scratch,check)!=header[2])
        return false;
    active=scratch;
    generations[slot]=generation;
    occupied[slot]=true;
    selected=10+slot;
    dirty=false;
    return true;
}

void MapMaker::backup()
{
    undo=active;
    canUndo=dirty=true;
}

void MapMaker::remove(unsigned index)
{
    backup();
    auto &m=active.info;
    const Tile t=active.tiles[index];
    std::memmove(active.items+t.start,active.items+t.start+t.count,
                 (m.items-t.start-t.count)*sizeof(Item));
    m.items-=t.count;
    --m.count;
    for (unsigned i=index;i<m.count;++i) {
        active.tiles[i]=active.tiles[i+1];
        active.tiles[i].start-=t.count;
    }
    bounds();
}

void MapMaker::preview()
{
    ghost=source>=0 ? active.tiles[source] : Tile{};
    if (source<0) ghost.light=0x7f7f7f80;
    ghost.type=type;
    ghost.rotation=rotation;
    ghost.x=cursorX;
    ghost.y=floor;
    ghost.z=cursorZ;
    const auto &m=active.info;
    valid=fits(active,ghost,moving ? source : -1) && (moving ||
        (m.count<220 && cost(active)+costs[type]+ghost.count<=5000 &&
         204+36*(m.count+1)+4*(m.items+ghost.count)<=8188));
    if (valid && !moving && ghost.count)
        for (unsigned g=0;g<10;++g) if (!groupSpace(g,-1,&ghost)) valid=false;
}

void MapMaker::place()
{
    if (!valid) return;
    backup();
    auto &m=active.info;
    if (moving) active.tiles[source]=ghost;
    else {
        std::copy_n(active.items+ghost.start,ghost.count,active.items+m.items);
        ghost.start=m.items;
        m.items+=ghost.count;
        active.tiles[m.count++]=ghost;
    }
    mode=Edit;
    bounds();
}

bool MapMaker::update(unsigned keys)
{
    if (keys) notice=nullptr;
    const bool back=keys&(BackButton|Y);
    if (mode==Text) { editText(keys); return true; }
    if (mode==Browse) {
        if (back || (keys&B)) return false;
        if (keys&(Left|Right)) {
            unsigned index=selected;
            do index=(index+(keys&Left ? 19 : 1))%20;
            while (index>=10 && !occupied[index-10]);
            if (!load(index)) notice="Map load failed";
        } else if (keys&A) {
            mode=Edit;
            cursorX=(left+right)/2;
            cursorZ=(top+bottom)/2;
        } else if ((keys&Up) && floor<highest) ++floor;
        else if ((keys&Down) && floor>lowest) --floor;
        return true;
    }
    if (mode==Routes) {
        if (back || (keys&(B|A))) mode=Edit;
        else if ((keys&Up) && floor<highest) ++floor;
        else if ((keys&Down) && floor>lowest) --floor;
        return true;
    }
    if (mode==Items || mode==Settings || mode==Light) {
        if (back || (keys&B)) {
            if (mode==Items) {
                char line[112];
                const auto &t=active.tiles[source];
                const int n=std::snprintf(line,sizeof line,
                    "[TS:mapmaker] tile=%u rotation=%u tileItems=%u total=%u modes=%u\n",
                    t.type,t.rotation,t.count,active.info.items,active.info.modes);
                if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
            }
            mode=Edit;
            return true;
        }
        if (mode==Items) editItem(keys);
        else if (mode==Settings) settings(keys);
        else light(keys);
        return true;
    }
    if (mode==Options || mode==Confirm) {
        if (back || (keys&B)) {
            mode=mode==Options ? Edit : Options;
            return true;
        }
        if (mode==Options) {
            if (keys&Up) option=(option+Commands-1)%Commands;
            if (keys&Down) option=(option+1)%Commands;
            if (option==Save && (keys&(Left|Right))) slot=(slot+(keys&Left ? 9 : 1))%10;
        }
        if (!(keys&A)) return true;
        if (option==Save && !writable[slot]) {
            notice="Slot unavailable. Choose another";
            return true;
        }
        if (mode==Options && (option==Clear || (option==Save && occupied[slot]) ||
                             (option==Leave && dirty))) {
            mode=Confirm;
            return true;
        }
        mode=Edit;
        if (option==CheckRoutes) {
            std::unique_ptr<MapRoutes> graph(new(std::nothrow) MapRoutes);
            if (graph && graph->build(*this) && graph->inspect(*this)) {
                floor=std::clamp(floor,lowest,highest);
                mode=Routes;
            } else notice=active.info.count ? "Cannot read map routes" : "Place a tile first";
        } else if (option==Configure) {
            pending=active.info;
            theme=active.info.theme;
            field=0;
            tune=0;
            while (tune<23 && tunes[tune].id!=active.info.tune) ++tune;
            mode=Settings;
        } else if (option==Undo && canUndo) {
            active=undo;
            dirty=true;
            canUndo=false;
            bounds();
        } else if (option==Clear) {
            backup();
            active.info.count=active.info.items=0;
            bounds();
            floor=cursorX=cursorZ=0;
        } else if (option==Save) {
            if (!active.info.count) { notice="Place a tile before saving"; return true; }
            const bool ok=save();
            if (!notice) notice=ok ? "Map saved" : "Save failed";
            char line[144];
            const int n=std::snprintf(line,sizeof line,"[TS:mapmaker] saveSlot=%u verified=%u generation=%u nameLength=%u descriptionLength=%u\n",
                slot+1,unsigned(ok),generations[slot],unsigned(std::strlen(active.info.name)),unsigned(std::strlen(active.info.description)));
            if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
        } else if (option==Leave && !load(selected)) notice="Map load failed";
        return true;
    }
    cursorX=std::clamp(cursorX+int(bool(keys&Right))-int(bool(keys&Left)),-20,19);
    cursorZ=std::clamp(cursorZ+int(bool(keys&Down))-int(bool(keys&Up)),-20,19);
    floor=std::clamp(floor+int(bool(keys&RightTrigger))-int(bool(keys&LeftTrigger)),-3,3);
    if (mode==Place) {
        if (back || (keys&B)) { mode=Edit; return true; }
        if (keys&X) rotation=(rotation+1)%4;
        if (source<0 && (keys&(White|Black))) type=(type+(keys&White ? 20 : 1))%21;
        preview();
        if (keys&A) place();
        return true;
    }
    if (back || (keys&StartButton)) {
        mode=Options;
        option=Resume;
        return true;
    }
    const int index=hit(cursorX,floor,cursorZ);
    if (keys&(White|LeftClick|RightClick)) {
        if (index<0) { notice="Select a tile first"; return true; }
        source=index;
        const auto &t=active.tiles[source];
        if (keys&RightClick) {
            color=t.light;
            pulse=t.pulse;
            phase=t.phase;
            field=0;
            mode=Light;
        } else {
            mode=Items;
            marker=0;
            const auto &list=points[active.info.theme][t.type];
            const int old=itemAt(t,list.data[marker].ref);
            kind=old<0 ? 0 : active.items[old].kind;
            editItem(0);
        }
    } else if ((keys&B) && index>=0) remove(index);
    else if ((keys&A) || ((keys&(X|Black)) && index>=0)) {
        source=index;
        moving=index>=0 && !(keys&Black);
        if (index>=0) {
            const auto &t=active.tiles[index];
            type=t.type;
            rotation=(t.rotation+bool(keys&X))%4;
            cursorX=t.x;
            cursorZ=t.z;
            floor=t.y;
        }
        mode=Place;
        preview();
    }
    return true;
}
}
