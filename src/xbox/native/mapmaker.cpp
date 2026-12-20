#include "mapmaker.h"
#include "../xbox_log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace tsx {
namespace {
constexpr char path[]="D:\\levels\\maps.xmm";
using File=std::unique_ptr<std::FILE,decltype(&std::fclose)>;
}

bool MapMaker::open()
{
    static_assert(sizeof(Shape)==246 && sizeof(Header)==172 && sizeof(Tile)==16 && sizeof(Item)==4);
    File file(std::fopen(path,"rb"),std::fclose);
    uint32_t prefix[3];
    if (!file || std::fread(prefix,sizeof prefix,1,file.get())!=1 ||
        std::memcmp(prefix,"XMM1",4) || prefix[1]!=21 || prefix[2]!=10 ||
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
    return load(0);
}

bool MapMaker::load(unsigned index)
{
    if (index>=10) return false;
    const auto &m=maps[index];
    File file(std::fopen(path,"rb"),std::fclose);
    if (!file || std::fseek(file.get(),offsets[index],SEEK_SET) ||
        std::fread(tiles,sizeof(Tile),m.count,file.get())!=m.count ||
        std::fread(items,sizeof(Item),m.items,file.get())!=m.items) return false;
    lowest=left=top=256;
    highest=right=bottom=-256;
    unsigned seen=0;
    for (unsigned i=0;i<m.count;++i) {
        const auto &t=tiles[i];
        if (t.type>=21 || t.rotation>=4 || t.start!=seen || seen+t.count>m.items) return false;
        seen+=t.count;
        const auto &s=shapes[t.type][t.rotation];
        lowest=std::min(lowest,int(t.y));
        highest=std::max(highest,t.y+s.height-1);
        left=std::min(left,int(t.x));
        right=std::max(right,t.x+s.width);
        top=std::min(top,int(t.z));
        bottom=std::max(bottom,t.z+s.depth);
    }
    if (seen!=m.items) return false;
    selected=index;
    floor=std::clamp(0,lowest,highest);
    char line[144];
    const int n=std::snprintf(line,sizeof line,
        "[TS:mapmaker] template=%u tiles=%u items=%u theme=%u music=%u floors=%d..%d\n",
        index+1,m.count,m.items,m.theme,m.tune,lowest,highest);
    if (n>0 && unsigned(n)<sizeof line) xboxLogWrite(line,unsigned(n));
    return true;
}
}
