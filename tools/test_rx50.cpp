// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Mikhail Revzin <p3.141592653589793238462643@gmail.com>
// Part of the dsk_tools project: https://github.com/Ptr314/dsk_tools
// Description: RX50 containers, RT-11 editing and read-only Files-11 ODS-1
#include "dsk_tools/dsk_tools.h"
#include "fs_host.h"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>
#include <stdexcept>

using namespace dsk_tools;
static void check(bool ok,const std::string & why) {if(!ok) throw std::runtime_error(why);}
static void put(BYTES & b,unsigned p,unsigned n) {b[p]=uint8_t(n);b[p+1]=uint8_t(n>>8);}
static void sum(BYTES & b,unsigned start,unsigned end) {
    unsigned s=0;for(unsigned p=start;p<start+end;p+=2)s+=b[p]|(unsigned(b[p+1])<<8);
    put(b,start+end,s);
}
static void write(const std::string & p,const BYTES & b) {
    UTF8_ofstream f(p,std::ios::binary);f.write(reinterpret_cast<const char *>(b.data()),b.size());check(f.good(),"write fixture "+p);
}
static BYTES read(const std::string & p) {
    const std::string s=utf8_read_file(p);return BYTES(s.begin(),s.end());
}
static DiskDefs defs() {const BYTES b=read(DSK_TOOLS_DISKDEFS);return parse_diskdefs(std::string(b.begin(),b.end()));}
static void r50(BYTES & b,unsigned p,const std::string & s,unsigned words) {
    for(unsigned i=0;i<words;++i) {uint16_t w;check(fsRT11::rad50_encode(s.substr(i*3,3),w),"RAD50 fixture");put(b,p+2*i,w);}
}
static BYTES rt11() {
    BYTES b(RX50_SIZE,0);
    // No home signature: the directory alone must identify this volume.
    put(b,3072,4);put(b,3076,1);put(b,3080,14);
    put(b,3082,RT11_E_PERM);r50(b,3084,"HELLO ",2);r50(b,3088,"BIN",1);put(b,3090,2);
    put(b,3096,RT11_E_MPTY);put(b,3104,784);put(b,3110,RT11_E_EOS);
    for(unsigned i=14*512;i<16*512;++i)b[i]=uint8_t(i*7);
    for(unsigned i=790*512;i<b.size();++i)b[i]=uint8_t(i*13+9);
    return b;
}
static void header(BYTES & b,unsigned n,const std::string & nm,const std::string & ext,unsigned ver,
                   const std::vector<std::pair<unsigned,unsigned>> & ranges,unsigned eof,bool dir=false,
                   unsigned next=0,unsigned segment=0) {
    const unsigned p=(n+2)*512;
    b[p]=23;b[p+1]=46;put(b,p+2,n);put(b,p+4,n+10);put(b,p+6,0x101);put(b,p+8,0x8080);
    b[p+13]=0;b[p+14]=1;put(b,p+16,dir?16:512);
    put(b,p+22,0);put(b,p+24,eof/512+1);put(b,p+26,eof%512);
    r50(b,p+46,nm+std::string(9-nm.size(),' '),3);r50(b,p+52,ext,1);put(b,p+54,ver);
    const std::string date="12DEC26123000";std::copy(date.begin(),date.end(),b.begin()+p+58);
    b[p+92]=uint8_t(segment);put(b,p+94,next);put(b,p+96,next?next+10:0);
    b[p+98]=1;b[p+99]=3;b[p+100]=uint8_t(ranges.size()*2);b[p+101]=200;
    unsigned at=p+102;
    for(const auto & range:ranges) {b[at+1]=uint8_t(range.second-1);put(b,at+2,range.first);at+=4;}
    sum(b,p,510);
}
static void entry(BYTES & b,unsigned p,unsigned n,const std::string & nm,const std::string & ext,unsigned ver) {
    put(b,p,n);put(b,p+2,n+10);r50(b,p+6,nm+std::string(9-nm.size(),' '),3);r50(b,p+12,ext,1);put(b,p+14,ver);
}
static BYTES ods1() {
    BYTES b(RX50_SIZE,0);
    put(b,512,1);put(b,516,2);put(b,518,64);put(b,520,1);put(b,524,0x102);
    const std::string volume="SYNTHETIC",sig="DFCFILE11A  ";
    std::copy(volume.begin(),volume.end(),b.begin()+526);std::copy(sig.begin(),sig.end(),b.begin()+1008);
    sum(b,512,58);sum(b,512,510);
    for (unsigned n:{1u,2u,4u,6u,17u,18u,19u,20u,21u}) b[1024+(n-1)/8]|=uint8_t(1u<<((n-1)%8));
    header(b,1,"INDEXF","SYS",1,{{0,70}},70*512);
    header(b,2,"BITMAP","SYS",1,{{110,2}},1024);
    header(b,4,"000000","DIR",1,{{100,1}},64,true);
    header(b,6,"ZZSYS","DIR",1,{{101,1}},48,true);
    header(b,17,"TEST","BIN",1,{{120,1},{130,1}},600);
    header(b,18,"TEST","BIN",2,{{140,1}},3);
    header(b,19,"CHAIN","BIN",1,{{150,1}},515,false,20);
    header(b,20,"CHAIN","BIN",1,{{160,1}},0,false,0,1);
    header(b,21,"EMPTY","BIN",1,{},0);
    entry(b,100*512,4,"000000","DIR",1);entry(b,100*512+16,6,"ZZSYS","DIR",1);
    entry(b,100*512+32,19,"CHAIN","BIN",1);entry(b,100*512+48,21,"EMPTY","BIN",1);
    entry(b,101*512,17,"TEST","BIN",1);entry(b,101*512+16,18,"TEST","BIN",2);
    entry(b,101*512+32,17,"ALIAS","BIN",3);
    std::fill(b.begin()+120*512,b.begin()+121*512,0x12);std::fill(b.begin()+130*512,b.begin()+131*512,0x34);
    b[140*512]='a';b[140*512+1]='b';b[140*512+2]='c';
    std::fill(b.begin()+150*512,b.begin()+151*512,0x56);std::fill(b.begin()+160*512,b.begin()+161*512,0x78);
    std::fill(b.begin()+111*512,b.begin()+111*512+100,0xFF);
    return b;
}
struct Disk {
    std::unique_ptr<diskImage> image;std::unique_ptr<fileSystem> fs;
    Disk(const std::string & path,const DiskDefs & d,const std::string & expected,bool manual=false) {
        std::string fmt,type,f;
        check(detect_fdd_type(path,fmt,type,f),"detect "+path);
        if(manual)type="TYPE_DEC:RX50";
        check(type=="TYPE_DEC:RX50" && f==expected,"type/filesystem "+path+" "+type+" "+f);
        image=prepare_image(path,fmt,type,d);check(bool(image)&&image->load(),"load "+path);
        fs=prepare_filesystem(image.get(),f,d);check(bool(fs)&&fs->open(),"mount "+path);
    }
};
static BYTES imd(const BYTES & physical,bool broken=false,unsigned tracks=80,unsigned heads=1,unsigned sectors=10) {
    const std::string h="IMD 1.18: synthetic floppy\x1a";BYTES out(h.begin(),h.end());
    for(int t=int(tracks)-1;t>=0;--t) for(unsigned head=0;head<heads;++head) {
        const bool maps=t==1 && head==0;
        for(unsigned v:{5u,unsigned(t),head|(maps?0xC0u:0u),sectors,2u})out.push_back(uint8_t(v));
        for(int n=int(sectors);n>0;--n)out.push_back(uint8_t(n));
        if(maps) {for(unsigned n=0;n<sectors;++n)out.push_back(uint8_t(t));for(unsigned n=0;n<sectors;++n)out.push_back(uint8_t(head));}
        for(int n=int(sectors)-1;n>=0;--n) {
            const auto start=physical.begin()+((t*heads+head)*sectors+n)*512;
            if(broken&&t==70&&n==9) {out.push_back(0);continue;}
            const bool compressed=std::count(start,start+512,*start)==512;
            out.push_back(compressed?2:1);
            out.insert(out.end(),start,start+(compressed?1:512));
        }
    }
    return out;
}
static UniversalFile find(fileSystem & fs,const std::string & name) {UniversalFile f{};check(fs.find_file(name,f),"find "+name);return f;}
static BYTES extract(fileSystem & fs,const UniversalFile & f) {BYTES b;check(fs.get_file(f,"FILE_BINARY",b),"extract "+f.name);return b;}

static void containers(const std::string & scratch,const DiskDefs & d,BYTES linear,const std::string & fs) {
    BYTES physical=linear;check(rx50_reorder(physical,true),"to physical");
    const std::string raw=scratch+"/disk.dsk",hfe=scratch+"/disk.hfe",ip=scratch+"/disk.imd";
    for(bool logical:{false,true}) {
        write(raw,logical?linear:physical);Disk disk(raw,d,fs,logical&&fs=="FILESYSTEM_RT11");
        check(*disk.image->get_buffer()==physical,"normalized sectors");
        check(disk.image->file_rx50_logical_order()==logical,"remember RAW order");
        BYTES out;check(create_writer("FILE_RAW_MSB",0,disk.image.get(),scratch+"/save-as.dsk")->write(out),"RAW save");
        check(out==(logical?linear:physical),"RAW order preserved on Save As");
        check(create_writer("FILE_HXC_HFE",0,disk.image.get())->write(out),"HFE save");write(hfe,out);
        Disk back(hfe,d,fs);check(*back.image->get_buffer()==physical,"HFE sectors");
        check(create_writer("FILE_RAW_MSB",0,back.image.get())->write(out)&&out==physical,"HFE to physical RAW");
    }
    write(ip,imd(physical));Disk disk(ip,d,fs);check(*disk.image->get_buffer()==physical,"IMD sectors and maps");
    StructDisk structured{};check(disk.image->load_structured(structured)&&structured.heads==1,"structured IMD");
    check(structured.tracks[78].cylinder_map.size()==10 && structured.tracks[79].cylinder_map.empty(),"per-track map flags");
    write(ip,imd(physical,true));Disk damaged(ip,d,fs);check(damaged.image->is_bad_sector(0,70,9),"missing IMD data");
    BYTES truncated=imd(physical);truncated.pop_back();write(ip,truncated);
    LoaderIMD loader(ip,"FILE_IMD","TYPE_DEC:RX50");BYTES out;
    check(!loader.load(out,disk.image->get_format()),"truncated IMD rejected");
}

static void synthetic(const std::string & scratch,const DiskDefs & d) {
    std::set<unsigned> positions;
    for(unsigned b=0;b<800;++b) {unsigned t,s;rx50_sector(b,t,s);check(t<80&&s<10,"CHS bounds");positions.insert(t*10+s);}
    check(positions.size()==800,"mapping bijective");
    for(const auto & p:std::vector<std::pair<unsigned,unsigned>>{{0,10},{1,12},{9,19},{10,22},{790,8},{799,7}}) {
        unsigned t,s;rx50_sector(p.first,t,s);check(t*10+s==p.second,"known block address");
    }
    auto geometry=prepare_image("", "FILE_RAW_MSB", "TYPE_DEC:RX50", d);
    check(bool(geometry),"RX50 diskdef");
    IbmTrackFormat profile;profile.gaps=geometry->get_format().gaps;
    BYTES track,special;check(ibm_format_track(profile,7,0,nullptr,0,track,special),"RX50 track layout");
    IbmTrackFields fields;ibm_track_fields(track.data(),track.size(),special.data(),true,fields);
    check(track.size()==6250 && fields.index_marks.empty() && fields.sectors.size()==10
        && fields.sectors[0].id_pos==41 && fields.sectors[0].track==7 && fields.sectors[0].id_crc_ok,"TO4 gaps, 8-byte ID sync and CRC");
    containers(scratch,d,rt11(),"FILESYSTEM_RT11");containers(scratch,d,ods1(),"FILESYSTEM_FILES11");
    // The shared IMD parser must retain the existing two-sided Irisha geometry.
    auto legacy_image=prepare_image("", "FILE_RAW_MSB", "TYPE_CPM:IRISHA-360-INT", d);
    check(bool(legacy_image),"legacy geometry");
    BYTES legacy(legacy_image->get_size());
    for(unsigned i=0;i<legacy.size();++i)legacy[i]=uint8_t(i*17+(i/512)*13);
    const std::string legacy_path=scratch+"/legacy.imd";
    write(legacy_path,imd(legacy,false,legacy_image->get_tracks(),legacy_image->get_heads(),legacy_image->get_sectors()));
    auto legacy_back=prepare_image(legacy_path,"FILE_IMD","TYPE_CPM:IRISHA-360-INT",d);
    check(legacy_back->load()&&*legacy_back->get_buffer()==legacy,"two-sided IMD regression");
    // Damage a data CRC on an RX50 HFE, keeping the address mark readable.
    BYTES physical=ods1();rx50_reorder(physical,true);
    HfeImage capture;track_hfe_params(geometry->get_format(),capture);
    for(unsigned t=0;t<80;++t)check(track_to_cells(geometry->get_format(),t,0,physical.data()+t*5120,capture.cells[t]),"HFE fixture");
    BYTES decoded,flags;mfm_decode(capture.cells[70],6250,decoded,flags);
    IbmTrackFields damaged_fields;ibm_track_fields(decoded.data(),decoded.size(),flags.data(),true,damaged_fields);
    check(damaged_fields.sectors.size()==10,"CRC test fields");
    decoded[damaged_fields.sectors[9].data_pos+1]^=1;
    mfm_encode(decoded.data(),flags.data(),decoded.size(),capture.cells[70]);
    BYTES damaged_hfe;hfe_write(capture,damaged_hfe);const std::string damaged_path=scratch+"/crc.hfe";write(damaged_path,damaged_hfe);
    Disk crc(damaged_path,d,"FILESYSTEM_FILES11");check(crc.image->is_bad_sector(0,70,9),"RX50 HFE CRC table");
    const std::string raw=scratch+"/edit.dsk";BYTES b=rt11();rx50_reorder(b,true);write(raw,b);
    Disk rt(raw,d,"FILESYSTEM_RT11");UniversalFile f{};f.fs=FS::Host;f.name="NEW.BIN";
    BYTES payload(1537,0xAB);check(rt.fs->put_file(f,"FILE_BINARY",payload,false),"RT-11 add");
    auto file=find(*rt.fs,"NEW.BIN");check(extract(*rt.fs,file).size()==2048,"RT-11 allocation");
    check(rt.fs->rename_file(file,"RENAM.BIN"),"RT-11 rename");file=find(*rt.fs,"RENAM.BIN");
    check(rt.fs->delete_file(file),"RT-11 delete");
    Files deleted;check(rt.fs->dir(deleted,true),"show deleted");
    const auto restored=std::find_if(deleted.begin(),deleted.end(),[](const UniversalFile & f){return f.name=="RENAM.BIN"&&f.is_deleted;});
    check(restored!=deleted.end()&&rt.fs->restore_file(*restored),"RT-11 restore");
    // Force a second directory segment: detection must validate later segments' own starts.
    for (unsigned i=0;i<80;++i) {
        char nm[16];std::snprintf(nm,sizeof(nm),"F%05u.BIN",i);f.name=nm;
        check(rt.fs->put_file(f,"FILE_BINARY",BYTES(512,uint8_t(i)),false),"RT-11 directory split");
    }
    BYTES saved;check(create_writer("FILE_RAW_MSB",0,rt.image.get())->write(saved),"save edit");write(raw,saved);
    Disk reopened(raw,d,"FILESYSTEM_RT11");check(extract(*reopened.fs,find(*reopened.fs,"RENAM.BIN"))[1536]==0xAB,"reopen edit");
    b=ods1();rx50_reorder(b,true);write(raw,b);Disk ods(raw,d,"FILESYSTEM_FILES11");
    check(find(*ods.fs,"ZZSYS;1/TEST.BIN;2").position[0]==18 && ods.fs->is_root(),"path lookup preserves current directory");
    UniversalFile absent{};check(!ods.fs->find_file("MISSING;1/CHAIN.BIN;1",absent),"invalid path cannot fall back to root");
    check(ods.fs->get_stats().int_values["free_space"]==RX50_SIZE,"storage bitmap statistics");
    check(!bool(ods.fs->get_caps()&FSCaps::Add),"read-only caps");check(!ods.fs->put_file(f,"FILE_BINARY",payload,false),"read-only operation");
    auto chain=extract(*ods.fs,find(*ods.fs,"CHAIN.BIN;1"));check(chain.size()==515&&chain[512]==0x78,"extension header");
    check(extract(*ods.fs,find(*ods.fs,"EMPTY.BIN;1")).empty(),"empty file");
    bool up;ods.fs->cd(find(*ods.fs,"ZZSYS;1"),up);check(!ods.fs->is_root(),"named directory");
    auto data=extract(*ods.fs,find(*ods.fs,"TEST.BIN;1"));check(data.size()==600&&data[511]==0x12&&data[512]==0x34,"fragmentation and EOF");
    check(extract(*ods.fs,find(*ods.fs,"TEST.BIN;2"))==BYTES({'a','b','c'}),"all versions");
    check(extract(*ods.fs,find(*ods.fs,"ALIAS.BIN;3"))==data,"directory alias and version binding");
    check(find(*ods.fs,"TEST.BIN;1").date.year==2026 && find(*ods.fs,"TEST.BIN;1").date.hour==12,"ODS-1 date/time");
    file=find(*ods.fs,"TEST.BIN;1");++file.position[1];BYTES out;check(!ods.fs->get_file(file,"",out),"FID sequence checked");
    ods.fs->cd_up();check(ods.fs->is_root(),"up navigation");
    // A corrupt sibling remains visible without preventing access to the good version.
    b=ods1();b[(17+2)*512+510]^=1;rx50_reorder(b,true);write(raw,b);Disk corrupt(raw,d,"FILESYSTEM_FILES11");
    corrupt.fs->cd(find(*corrupt.fs,"ZZSYS;1"),up);
    check(!corrupt.fs->get_file(find(*corrupt.fs,"TEST.BIN;1"),"",out),"bad header rejected");
    check(extract(*corrupt.fs,find(*corrupt.fs,"TEST.BIN;2")).size()==3,"good sibling accessible");
    // An otherwise valid header whose allocation bit is clear is stale.
    b=ods1();b[1024+(18-1)/8]&=uint8_t(~(1u<<((18-1)%8)));rx50_reorder(b,true);write(raw,b);
    Disk stale(raw,d,"FILESYSTEM_FILES11");stale.fs->cd(find(*stale.fs,"ZZSYS;1"),up);
    check(!stale.fs->get_file(find(*stale.fs,"TEST.BIN;2"),"",out),"free header cannot satisfy stale FID");
    // Reject an extent which runs past the medium, keeping an unrelated file usable.
    b=ods1();b[19*512+103]=1;put(b,19*512+104,799);sum(b,19*512,510);rx50_reorder(b,true);write(raw,b);
    Disk outside(raw,d,"FILESYSTEM_FILES11");outside.fs->cd(find(*outside.fs,"ZZSYS;1"),up);
    check(!outside.fs->get_file(find(*outside.fs,"TEST.BIN;1"),"",out),"extent outside image");
    check(extract(*outside.fs,find(*outside.fs,"TEST.BIN;2")).size()==3,"unrelated extent remains readable");
    // A name string alone cannot identify a corrupt Files-11 home block.
    b=ods1();b[512+58]^=1;rx50_reorder(b,true);write(raw,b);
    check(rx50_filesystem(b)==FS::None,"home checksum required");
    auto invalid_image=prepare_image(raw,"FILE_RAW_MSB","TYPE_DEC:RX50",d);check(invalid_image->load(),"load corrupt volume");
    auto invalid_fs=prepare_filesystem(invalid_image.get(),"FILESYSTEM_FILES11",d);
    check(!invalid_fs->open(),"corrupt home cannot mount");
    // A cyclic extension header must not hang or return partial contents.
    b=ods1();put(b,22*512+94,19);put(b,22*512+96,29);sum(b,22*512,510);rx50_reorder(b,true);write(raw,b);
    Disk loop(raw,d,"FILESYSTEM_FILES11");check(!loop.fs->get_file(find(*loop.fs,"CHAIN.BIN;1"),"",out),"cycle rejected");
}

static void samples(const std::string & root,const std::string & scratch,const DiskDefs & d) {
    unsigned volumes=0,files=0,errors=0;
    for(const std::string folder:{"","001","003","004","005","006","007"}) {
        std::vector<std::string> names;
        // host filesystem handles UTF-8 paths and platform directory enumeration.
        fsHost host(nullptr);bool up;host.cd(root+"/"+folder,up);Files entries;
        if(!host.dir(entries,false))continue;
        for(const auto & entry:entries) {
            if(entry.is_dir || get_file_ext(entry.name)!=".dsk")continue;
            const std::string source=root+"/"+folder+"/"+entry.name;
            const BYTES raw=read(source);if(raw.size()!=RX50_SIZE)continue;
            const FS kind=rx50_filesystem(raw);if(kind==FS::None)continue;
            const std::string fs=kind==FS::Files11?"FILESYSTEM_FILES11":"FILESYSTEM_RT11";
            Disk disk(source,d,fs);++volumes;Files list;check(disk.fs->dir(list,false),"sample directory");
            if(folder.empty()) {
                const unsigned expected=entry.name=="dump-003.dsk"?16:entry.name=="dump-OSA.dsk"?14:7;
                check(list.size()==expected,"MC0515 directory count");
            }
            std::function<void(unsigned)> walk=[&](unsigned depth) {
                check(depth<32,"directory cycle");Files current;check(disk.fs->dir(current,false),"sample child directory");
                for(const auto & f:current) {
                    if(f.name=="..")continue;
                    if(f.is_dir) {bool up;disk.fs->cd(f,up);walk(depth+1);disk.fs->cd_up();}
                    else {BYTES data;if(disk.fs->get_file(f,"FILE_BINARY",data)) {++files;check(data.size()==f.size,"sample exact EOF");}else ++errors;}
                }
            };walk(0);
            BYTES hfe;check(create_writer("FILE_HXC_HFE",0,disk.image.get())->write(hfe),"sample HFE");
            const std::string temp=scratch+"/sample.hfe";write(temp,hfe);Disk back(temp,d,fs);
            check(*back.image->get_buffer()==raw,"sample HFE physical sectors");
        }
    }
    check(volumes>=68,"all 64 ODS-1 and 4 RT-11 samples");
    std::printf("samples: %u volumes, %u readable files, %u damaged entries\n",volumes,files,errors);
}
int main(int argc,char ** argv) {
    try {
        check(argc>=2,"scratch directory required");const DiskDefs d=defs();synthetic(argv[1],d);
        if(argc>2)samples(argv[2],argv[1],d);
        std::puts("RX50 / ODS-1: OK");return 0;
    } catch(const std::exception & e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
