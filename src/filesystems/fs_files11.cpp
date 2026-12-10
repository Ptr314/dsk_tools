// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: Files-11 ODS-1 headers, directories and exact-byte extraction

#include "fs_files11.h"
#include "fs_rt11.h"
#include "dsk_tools/core.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace dsk_tools {
namespace {
    unsigned word(const BYTES & b, unsigned p) { return b[p] | (unsigned(b[p+1]) << 8); }
    unsigned longword(const BYTES & b, unsigned p) { return (word(b,p) << 16) | word(b,p+2); }
    bool checksum(const BYTES & b, unsigned end) {
        if (b.size() != 512 || end > 510) return false;
        unsigned sum = 0;
        for (unsigned p = 0; p < end; p += 2) sum += word(b,p);
        return (sum & 65535) == word(b,end);
    }
    std::string text(const BYTES & b, unsigned p, unsigned n) {
        std::string s(b.begin()+p,b.begin()+p+n);
        const size_t zero = s.find('\0');
        if (zero != std::string::npos) s.resize(zero);
        return trim(s," ");
    }
    std::string name(const BYTES & b, unsigned p) {
        std::string s;
        for (unsigned i=0;i<3;++i) {
            if (word(b,p+2*i) >= 64000) return "";
            s += fsRT11::rad50_decode(word(b,p+2*i));
        }
        if (word(b,p+6) >= 64000) return "";
        s = trim(s," ");
        if (s.empty()) return "";
        return s + "." + trim(fsRT11::rad50_decode(word(b,p+6))," ");
    }
}

bool fsFiles11::home_is_valid(const BYTES & h)
{
    if (h.size()!=512 || !checksum(h,58) || !checksum(h,510)) return false;
    const std::string signature = text(h,496,12);
    return (signature=="DECFILE11A" || signature=="DFCFILE11A")
        && (word(h,12)>>8)==1 && word(h,0)>0 && word(h,0)<RX50_BLOCKS
        && longword(h,2)>=2 && longword(h,2)<RX50_BLOCKS && word(h,6)>=16
        && word(h,6)<=word(h,0)*4096;
}

bool fsFiles11::index_is_valid(const BYTES & h)
{
    return h.size()==512 && checksum(h,510) && word(h,2)==1 && word(h,4)!=0
        && h[0]>=23 && h[1]>h[0] && unsigned(h[1])*2+10<=510;
}

Result fsFiles11::read_block(unsigned block, BYTES & out) const
{
    if (block>=blocks) return Result::error(ErrorCode::ReadError);
    unsigned track=block/10, sector=block%10;
    if (image->get_type_id()=="TYPE_DEC:RX50") rx50_sector(block,track,sector);
    const uint8_t * p=image->get_sector_data(0,track,sector);
    if (!p || image->is_bad_sector(0,track,sector)) return Result::error(ErrorCode::ReadError);
    out.assign(p,p+512);
    return Result::ok();
}

FileDate fsFiles11::header_date(const BYTES & raw, unsigned offset)
{
    FileDate d;
    if (offset+13>raw.size()) return d;
    const std::string date=text(raw,offset,7), time=text(raw,offset+7,6);
    if (date.size()!=7 || date[0]<'0' || date[0]>'9' || date[1]<'0' || date[1]>'9'
        || date[5]<'0' || date[5]>'9' || date[6]<'0' || date[6]>'9') return d;
    const std::string months="JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";
    const size_t month=months.find(date.substr(2,3));
    if (month==std::string::npos || month%3) return d;
    const unsigned year=(date[5]-'0')*10+date[6]-'0';
    d.year=static_cast<uint16_t>(year<70?2000+year:1900+year);
    d.month=static_cast<uint8_t>(month/3+1);
    d.day=static_cast<uint8_t>((date[0]-'0')*10+date[1]-'0');
    if (time.size()==6 && time.find_first_not_of("0123456789")==std::string::npos) {
        const unsigned hour=(time[0]-'0')*10+time[1]-'0', minute=(time[2]-'0')*10+time[3]-'0';
        if (hour<24 && minute<60) { d.hour=static_cast<int8_t>(hour); d.minute=static_cast<int8_t>(minute); }
    }
    return d.valid()?d:FileDate();
}

Result fsFiles11::decode_header(const BYTES & raw, Header & h) const
{
    if (!checksum(raw,510)) return Result::error(ErrorCode::ReadError);
    const unsigned id=unsigned(raw[0])*2, mp=unsigned(raw[1])*2;
    if (id<46 || id+10>mp || mp+10>510 || (word(raw,6)>>8)!=1)
        return Result::error(ErrorCode::ReadError);
    h=Header(); h.raw=raw; h.number=word(raw,2); h.sequence=word(raw,4);
    h.name=name(raw,id); h.version=word(raw,id+8); h.directory=h.name.size()>=4 && h.name.substr(h.name.size()-4)==".DIR"
        && raw[14]==1 && word(raw,16)==16;
    h.segment=raw[mp]; h.next=word(raw,mp+2); h.next_sequence=word(raw,mp+4);
    const unsigned count_size=raw[mp+6], lbn_size=raw[mp+7], used=raw[mp+8], maximum=raw[mp+9];
    // ODS-1's implemented retrieval pointer: 24-bit PDP-11 LBN and 8-bit count minus one.
    if (count_size!=1 || lbn_size!=3 || used%2 || used>maximum || mp+10+2*used>510
        || raw[mp+1]!=0 || !h.number || h.number>max_files || !h.sequence)
        return Result::error(ErrorCode::ReadError);
    for (unsigned p=mp+10;p<mp+10+2*used;p+=4) {
        Extent e{(unsigned(raw[p])<<16)|word(raw,p+2),unsigned(raw[p+1])+1};
        if (e.block>=blocks || e.count>blocks-e.block || h.allocated>blocks-e.count)
            return Result::error(ErrorCode::ReadError);
        h.allocated+=e.count; h.extents.push_back(e);
    }
    const unsigned eof_block=longword(raw,22), first_free=word(raw,26);
    if (first_free>511 || eof_block>blocks+1) return Result::error(ErrorCode::ReadError);
    // Reserved system files may have no FCS attributes; their entire allocation is data.
    h.eof=eof_block?(eof_block-1)*512+first_free:h.allocated*512;
    h.date=header_date(raw,id+12);
    if (!h.date.valid()) h.date=header_date(raw,id+25);
    return Result::ok();
}

Result fsFiles11::read_header(unsigned number, unsigned sequence, Header & h) const
{
    if (!number || number>max_files || (number-1)/8>=index_bitmap.size()
        || !(index_bitmap[(number-1)/8]&(1u<<((number-1)%8)))) return Result::error(ErrorCode::ReadError);
    unsigned block=bitmap_lbn+bitmap_blocks+number-1;
    if (number>16) {
        const unsigned index=1+bitmap_blocks+number;
        if (index>=index_blocks.size()) return Result::error(ErrorCode::ReadError);
        block=index_blocks[index];
    }
    BYTES raw; auto res=read_block(block,raw);
    if (!res) return res;
    res=decode_header(raw,h);
    if (!res || h.number!=number || (sequence && h.sequence!=sequence)) return Result::error(ErrorCode::ReadError);
    return Result::ok();
}

Result fsFiles11::file_map(unsigned number, unsigned sequence, Header & h, std::vector<Extent> & out) const
{
    out.clear(); auto res=read_header(number,sequence,h);
    if (!res || h.segment) return Result::error(ErrorCode::ReadError);
    Header part=h; std::set<unsigned> seen; unsigned segment=0, total=0;
    do {
        if (!seen.insert(part.number).second || part.segment!=segment++) return Result::error(ErrorCode::ReadError);
        for (const auto & e:part.extents) {
            if (total>blocks-e.count) return Result::error(ErrorCode::ReadError);
            out.push_back(e); total+=e.count;
        }
        if (!part.next) break;
        if (!part.next_sequence) return Result::error(ErrorCode::ReadError);
        res=read_header(part.next,part.next_sequence,part);
        if (!res) return res;
    } while (true);
    h.allocated=total;
    if (!longword(h.raw,22)) h.eof=total*512;
    if (h.eof>total*512) return Result::error(ErrorCode::ReadError);
    return Result::ok();
}

Result fsFiles11::read_contents(unsigned number, unsigned sequence, BYTES & out, bool allocated) const
{
    out.clear(); Header h; std::vector<Extent> extents;
    auto res=file_map(number,sequence,h,extents); if (!res) return res;
    const unsigned size=allocated?h.allocated*512:h.eof;
    BYTES result;
    for (const auto & e:extents)
        for (unsigned n=0;n<e.count && result.size()<size;++n) {
            BYTES block; res=read_block(e.block+n,block); if (!res) return res;
            const unsigned take=std::min<unsigned>(512,size-static_cast<unsigned>(result.size()));
            result.insert(result.end(),block.begin(),block.begin()+take);
        }
    if (result.size()!=size) return Result::error(ErrorCode::ReadError);
    out.swap(result); return Result::ok();
}

Result fsFiles11::open()
{
    is_open=false; path.clear(); index_blocks.clear(); index_bitmap.clear(); stats_valid=false;
    if (!image->get_loaded()) return Result::error(ErrorCode::OpenNotLoaded);
    if (image->get_heads()!=1 || image->get_tracks()!=80 || image->get_sectors()!=10 || image->get_sector_size()!=512)
        return Result::error(ErrorCode::OpenBadFormat);
    blocks=RX50_BLOCKS;
    BYTES home; auto res=read_block(1,home);
    if (!res || !home_is_valid(home)) return Result::error(ErrorCode::OpenBadFormat);
    bitmap_blocks=word(home,0); bitmap_lbn=longword(home,2); max_files=word(home,6);
    volume_name=text(home,14,12);
    if (bitmap_lbn>=blocks || bitmap_blocks>blocks-bitmap_lbn) return Result::error(ErrorCode::OpenBadFormat);
    for (unsigned n=0;n<bitmap_blocks;++n) {
        BYTES bitmap; res=read_block(bitmap_lbn+n,bitmap); if (!res) return res;
        index_bitmap.insert(index_bitmap.end(),bitmap.begin(),bitmap.end());
    }
    Header index; res=read_header(1,0,index);
    if (!res || !index_is_valid(index.raw)) return Result::error(ErrorCode::OpenBadFormat);
    // Bootstrap the first map before following extension headers through INDEXF itself.
    for (const auto & e:index.extents) for (unsigned n=0;n<e.count;++n) index_blocks.push_back(e.block+n);
    std::vector<Extent> extents; res=file_map(1,index.sequence,index,extents);
    if (!res) return res;
    index_blocks.clear();
    for (const auto & e:extents) for (unsigned n=0;n<e.count;++n) index_blocks.push_back(e.block+n);
    Header root; res=read_header(4,0,root);
    if (!res || !root.directory) return Result::error(ErrorCode::OpenBadFormat);
    path.push_back(std::make_pair(4u,std::string()));
    is_open=true; return Result::ok();
}

FSCaps fsFiles11::get_caps()
{
    return FSCaps::Dirs|FSCaps::Types|FSCaps::Protect|FSCaps::Date|FSCaps::Export;
}

Result fsFiles11::directory(Files & files) const
{
    if (!is_open || path.empty()) return Result::error(ErrorCode::OpenBadFormat);
    BYTES bytes; auto res=read_contents(path.back().first,0,bytes);
    if (!res || bytes.size()%16) return Result::error(ErrorCode::DirError);
    for (unsigned p=0;p<bytes.size();p+=16) {
        const unsigned number=word(bytes,p), sequence=word(bytes,p+2), version=word(bytes,p+14);
        if (!number || number==4 || number>max_files || !sequence || word(bytes,p+4)!=0) continue;
        const std::string base=name(bytes,p+6);
        if (base.empty()) continue;
        Header h; std::vector<Extent> extents;
        res=file_map(number,sequence,h,extents);
        UniversalFile f{}; f.fs=get_fs();
        f.name=base+";"+std::to_string(version);
        f.position={number,sequence,version};
        f.original_name.assign(bytes.begin()+p,bytes.begin()+p+16);
        f.type_preferred=PreferredType::Binary;
        // Keep a damaged entry visible. Its FID is preserved, and extraction reports the error.
        if (res) {
            if (h.directory && std::any_of(path.begin(),path.end(),[&](const std::pair<unsigned,std::string> & item) {return item.first==number;})) continue;
            f.is_dir=h.directory;
            if (f.is_dir) f.name=base.substr(0,base.size()-4)+";"+std::to_string(version);
            f.size=h.eof; f.date=h.date; f.attributes=word(h.raw,10);
            f.is_protected=(f.attributes&0x8888)!=0;
            f.type_label=f.is_dir?"DIR":base.substr(base.find_last_of('.')+1);
            f.metadata=h.raw;
        } else { f.type_label="?"; }
        files.push_back(f);
    }
    return Result::ok();
}

Result fsFiles11::dir(Files & files, bool)
{
    files.clear();
    if (!is_root()) { UniversalFile up{}; up.fs=get_fs(); up.name=".."; up.is_dir=true; files.push_back(up); }
    return directory(files);
}
Result fsFiles11::find_file(const std::string & n, UniversalFile & file)
{
    const size_t slash=n.find_last_of('/');
    if (slash!=std::string::npos) {
        const auto saved=path;
        if (!n.empty() && n[0]=='/') path.resize(std::min<size_t>(1,path.size()));
        std::istringstream input(n.substr(0,slash)); std::string part;
        while (std::getline(input,part,'/')) {
            if (part.empty() || part==".") continue;
            if (part=="..") {cd_up();continue;}
            UniversalFile folder{};
            if (!find_file(part,folder) || !folder.is_dir) {path=saved;return Result::error(ErrorCode::NotFound);}
            const size_t before=path.size();bool up;cd(folder,up);
            if (path.size()==before) {path=saved;return Result::error(ErrorCode::NotFound);}
        }
        const auto res=find_file(n.substr(slash+1),file);
        path=saved; return res;
    }
    Files files; auto res=directory(files); if (!res) return res;
    for (const auto & f:files) if (to_upper(f.name)==to_upper(n)) {file=f;return Result::ok();}
    return Result::error(ErrorCode::NotFound);
}
Result fsFiles11::get_file(const UniversalFile & f, const std::string & format, BYTES & out) const
{
    out.clear();
    if (!is_open || f.fs!=get_fs() || f.is_dir || f.position.size()!=3 || (!format.empty() && format!="FILE_BINARY"))
        return Result::error(ErrorCode::IncorrectRequest);
    Header h; auto res=read_header(f.position[0],f.position[1],h);
    // Directory names (and versions) are bindings to a FID, not the header's ident name.
    // P/OS uses aliases extensively, including multiple names for its EOF placeholder file.
    if (!res || f.original_name.size()!=16 || word(f.original_name,0)!=f.position[0]
        || word(f.original_name,2)!=f.position[1] || word(f.original_name,14)!=f.position[2])
        return Result::error(ErrorCode::ReadError);
    return read_contents(f.position[0],f.position[1],out);
}
void fsFiles11::cd_up() { if (path.size()>1) path.pop_back(); }
void fsFiles11::cd(const UniversalFile & f, bool & updir)
{
    updir=f.name=="..";
    if (updir) { cd_up(); return; }
    if (!f.is_dir || f.position.size()!=3) return;
    Header h; auto res=read_header(f.position[0],f.position[1],h);
    if (!res || !h.directory) return;
    for (const auto & item:path) if (item.first==h.number) return;
    path.push_back(std::make_pair(h.number,f.name));
}
void fsFiles11::cd(const std::string & input, bool & updir)
{
    const auto saved=path;
    if (!input.empty() && input[0]=='/') path.resize(std::min<size_t>(1,path.size()));
    std::istringstream stream(input); std::string part; updir=false;
    while (std::getline(stream,part,'/')) {
        if (part.empty() || part==".") continue;
        if (part=="..") { cd_up(); continue; }
        UniversalFile f{};
        if (!find_file(part,f) || !f.is_dir) {path=saved;return;}
        const size_t before=path.size(); bool up; cd(f,up);
        if (path.size()==before) {path=saved;return;}
    }
    updir=path.size()<saved.size();
}
std::string fsFiles11::information()
{
    return "Files-11 ODS-1\n{$PRODOS_VOLUME_NAME}: "+volume_name+"\n";
}
std::string fsFiles11::file_info(const UniversalFile & f)
{
    if (f.position.size()!=3) return "";
    Header h; auto res=read_header(f.position[0],f.position[1],h);
    if (!res) return "{$ERROR}: {$FILE_HAS_ERRORS}\n";
    std::ostringstream out;
    out << "Files-11 ODS-1\nFID: " << h.number << "," << h.sequence << ",0\n"
        << "UIC: [" << std::oct << unsigned(h.raw[9]) << "," << unsigned(h.raw[8]) << "]\n"
        << std::dec << "{$FILES11_VERSION}: " << f.position[2] << "\nEOF: " << h.eof
        << "\n{$FILES11_RECORD_TYPE}: " << unsigned(h.raw[14]) << "\n{$FILES11_RECORD_ATTRIBUTES}: " << unsigned(h.raw[15])
        << "\n{$FILES11_RECORD_SIZE}: " << word(h.raw,16) << "\n";
    return out.str();
}
void fsFiles11::update_stats()
{
    m_stats.int_values.clear(); m_stats.int_values["image_size"]=blocks*512;
    BYTES bitmap; unsigned free=0;
    if (read_contents(2,0,bitmap,true) && bitmap.size()>=512+(blocks+7)/8) {
        for (unsigned b=0;b<blocks;++b) if (bitmap[512+b/8]&(1u<<(b%8))) ++free;
        m_stats.int_values["total_space"]=blocks*512;
        m_stats.int_values["free_space"]=free*512;
        m_stats.int_values["occupied_space"]=(blocks-free)*512;
    }
    stats_valid=true;
}
SectorTypeMap fsFiles11::get_sector_type_map()
{
    SectorTypeMap result;
    BYTES bitmap; read_contents(2,0,bitmap,true);
    for (unsigned b=0;b<blocks;++b) {
        unsigned t=b/10,s=b%10;
        if (image->get_type_id()=="TYPE_DEC:RX50") rx50_sector(b,t,s);
        result[{{0,t,s}}]=image->is_bad_sector(0,t,s)?SectorType::Bad
            : bitmap.size()>512+b/8 && (bitmap[512+b/8]&(1u<<(b%8)))?SectorType::Empty:SectorType::Ok;
    }
    for (unsigned n=1;n<=max_files;++n) {
        Header h; std::vector<Extent> extents;
        if (!file_map(n,0,h,extents)) continue;
        for (const auto & e:extents) for (unsigned i=0;i<e.count;++i) {
            unsigned t=(e.block+i)/10,s=(e.block+i)%10;
            if (image->get_type_id()=="TYPE_DEC:RX50") rx50_sector(e.block+i,t,s);
            auto & cell=result[{{0,t,s}}];
            if (cell!=SectorType::Bad) cell=n<=3?SectorType::System:h.directory?SectorType::Catalog:SectorType::File;
        }
    }
    return result;
}
}
