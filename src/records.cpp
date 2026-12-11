// SPDX-License-Identifier: GPL-3.0-only
#include "records.h"
#include <algorithm>
#include <stdexcept>

namespace ewaib {
namespace {
void put(std::vector<std::uint8_t>& b, std::size_t p, std::uint64_t v, unsigned n) {
    for (unsigned i=0;i<n;++i) b[p+i]=static_cast<std::uint8_t>(v>>(8*i));
}
std::uint64_t get(const std::uint8_t* b, unsigned n) {
    std::uint64_t v=0; for(unsigned i=0;i<n;++i) v|=std::uint64_t(b[i])<<(8*i); return v;
}
void validate(const Record& r) {
    if (r.payload.size()>max_payload || static_cast<unsigned>(r.kind)>3 || (r.flags & ~15u) ||
        ((r.flags&CrcValid) && !(r.flags&CrcKnown)) ||
        ((r.kind==Kind::End || r.kind==Kind::Gap) && (!r.payload.empty() || r.flags)))
        throw std::runtime_error("invalid EWAIB record fields");
}
}
std::vector<std::uint8_t> encode(const Record& r) {
    validate(r);
    std::vector<std::uint8_t> b(header_size+r.payload.size(),0);
    b[0]='E';b[1]='W';b[2]='R';b[3]='1';b[4]=1;b[5]=static_cast<std::uint8_t>(r.kind);
    put(b,6,r.flags,2);put(b,8,header_size,2);put(b,12,r.payload.size(),4);
    put(b,16,r.timestamp_ns,8);put(b,24,r.sample_offset,8);
    std::copy(r.payload.begin(),r.payload.end(),b.begin()+header_size);return b;
}
bool read_record(const Read& read, Record& r) {
    std::array<std::uint8_t,header_size> h{};
    const auto n=read(h.data(),h.size()); if(!n) return false;
    if(n!=h.size()) throw std::runtime_error("truncated record header");
    if(h[0]!='E'||h[1]!='W'||h[2]!='R'||h[3]!='1'||h[4]!=1||get(h.data()+8,2)!=header_size||get(h.data()+10,2))
        throw std::runtime_error("unsupported record magic/version/header");
    const auto length=get(h.data()+12,4);
    if(length>max_payload) throw std::runtime_error("record length exceeds 1024");
    r={};r.kind=static_cast<Kind>(h[5]);r.flags=static_cast<std::uint16_t>(get(h.data()+6,2));
    r.timestamp_ns=get(h.data()+16,8);r.sample_offset=get(h.data()+24,8);
    r.payload.resize(static_cast<std::size_t>(length));validate(r);
    if(length && read(r.payload.data(),r.payload.size())!=length) throw std::runtime_error("truncated record body");
    return true;
}
bool decode_sw(const Record& in, Record& out) {
    if(in.kind!=Kind::LoRa || (in.flags&(CrcKnown|CrcValid))!=(CrcKnown|CrcValid)) return false;
    const auto& p=in.payload;
    const bool pref=p.size()>=4&&p[1]=='S'&&p[2]=='W';
    const std::size_t o=pref?1:0;
    if(p.size()<o+4||p[o]!='S'||p[o+1]!='W') return false;
    const auto size=p.size()-o;const auto type=p[o+2];
    if(type==1) {
        if(size!=64-(pref?1u:0u)) return false;
        const auto n=p[o+4]; if(!n||5u+n+10u>size) return false;
    } else if(type==3) {
        if(size!=10-(pref?1u:0u)) return false;
    } else if(type==2) {
        if(size<8) return false;
        const auto n=(unsigned(p[o+6])<<8)|p[o+7];
        // The copied assembler's prefix profile always carries the last byte in
        // the next prefixed packet. Full prefixed type-2 layouts are unsupported.
        if(!n||n>247|| (pref ? size+1!=8+n : size!=8+n)) return false;
    } else return false;
    out=in;out.kind=Kind::SW;if(pref)out.flags|=Prefixed;else out.flags&=~Prefixed;
    return true;
}
}
