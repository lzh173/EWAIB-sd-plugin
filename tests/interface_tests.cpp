// SPDX-License-Identifier: GPL-3.0-only
#include "records.h"
#include "iq_source.h"
#include "lora_business.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace ewaib;
void require(bool b){if(!b)throw std::runtime_error("contract assertion failed");}
void expect_bad(std::vector<std::uint8_t> b){std::size_t pos=0;Record out;bool threw=false;try{read_record([&](std::uint8_t* p,std::size_t n){auto c=std::min(n,b.size()-pos);std::copy_n(b.data()+pos,c,p);pos+=c;return c;},out);}catch(const std::exception&){threw=true;}require(threw);}
std::uint32_t crc(const std::vector<std::uint8_t>& b){std::uint32_t c=~0u;for(auto v:b){c^=v;for(int i=0;i<8;++i)c=(c>>1)^(0xedb88320u&(0u-(c&1)));}return ~c;}
void be(std::vector<std::uint8_t>& b,std::uint32_t v,int n){for(int i=n-1;i>=0;--i)b.push_back(static_cast<std::uint8_t>(v>>(i*8)));}
Record wrap(std::vector<std::uint8_t> p,std::uint64_t t){Record r;r.flags=CrcKnown|CrcValid;r.timestamp_ns=t;r.payload=std::move(p);return r;}
void test_sw(bool prefixed){
    const std::vector<std::uint8_t> data{'t','e','s','t'};const auto id=crc(data);
    std::vector<std::uint8_t> a{'S','W',1,7,5,'a','.','b','i','n'};be(a,data.size(),4);be(a,id,4);be(a,1,2);a.resize(64);
    std::vector<std::uint8_t> b{'S','W',2,7,0,0,0,4};b.insert(b.end(),data.begin(),data.end());
    std::vector<std::uint8_t> c{'S','W',3,7,0,1};be(c,id,4);
    if(prefixed){a.pop_back();a.insert(a.begin(),0);const auto tail=b.back();b.pop_back();b.insert(b.begin(),0);c.pop_back();c.insert(c.begin(),tail);}
    lora::Assembler assembler;
    std::uint64_t t=0;for(auto p:{a,b,c}){Record sw;require(decode_sw(wrap(p,t++),sw));require(sw.payload==p);require(bool(sw.flags&Prefixed)==prefixed);assembler.ingest(sw.payload,sw.timestamp_ns/1e9);}
    const auto files=assembler.files();require(files.size()==1&&files[0].data==data&&files[0].crc_valid);
    const auto summary=assembler.snapshot_summary();require(summary.total_completed==1&&summary.total_crc_valid==1&&summary.completed.size()==1&&summary.completed[0].bytes==data.size()&&summary.completed[0].crc_valid);
    if(prefixed){b.push_back(data.back());Record sw;require(!decode_sw(wrap(b,0),sw));}
}
int main(){try{
    Record r=wrap({'S','W',3,1,0,1,0,0,0,0},123456789);r.sample_offset=200;
    auto bytes=encode(r);Record out;std::size_t pos=0;
    require(read_record([&](std::uint8_t* p,std::size_t n){const auto c=std::min(n,bytes.size()-pos);std::copy_n(bytes.data()+pos,c,p);pos+=c;return c;},out));
    require(out.payload==r.payload&&out.timestamp_ns==r.timestamp_ns&&out.sample_offset==200&&out.flags==r.flags);
    auto bad=bytes;bad[4]=2;expect_bad(bad);bad=bytes;bad[12]=1;bad[13]=4;expect_bad(bad);bad=bytes;bad.resize(31);expect_bad(bad);bad=bytes;bad.pop_back();expect_bad(bad);bad=bytes;bad[6]=2;expect_bad(bad);bad=bytes;bad[5]=9;expect_bad(bad);
    Record unknown=r;unknown.flags=0;require(!decode_sw(unknown,out));test_sw(false);test_sw(true);
    const auto path=std::filesystem::current_path()/"iq_contract_fixture.raw";
    {std::ofstream f(path,std::ios::binary);const unsigned char b[]={0,127,128,255};f.write(reinterpret_cast<const char*>(b),4);}
    {IQSource source(path.string(),"cs8");auto v=source.read(100);require(v.size()==2&&v[0].real()==0&&v[0].imag()==1&&v[1].real()< -1);require(source.read(100).empty());}
    {std::ofstream f(path,std::ios::binary|std::ios::trunc);f.put(0);}
    bool truncated=false;try{IQSource source(path.string(),"cs8");source.read(10);}catch(...){truncated=true;}require(truncated);
    // Fixture is a fixed test-owned path, created above.
    std::filesystem::remove(path);
    std::cout<<"record bounds/version/truncation/CRC, SW standard/prefix/cross-packet, IQ contracts passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
