#pragma once
#include "storage.hpp"
#include "package/save_manager/save_manager_api.h"
#include <algorithm>
#include <charconv>
#include <set>
#include <tuple>
#include <wincrypt.h>
#pragma comment(lib,"crypt32.lib")

namespace sm {
inline bool token(std::string_view v) {
    return !v.empty() && v.size() <= 64 && v.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == v.npos;
}
inline unsigned number(std::string_view v) {
    unsigned out{};
    auto r = std::from_chars(v.data(),v.data()+v.size(),out);
    require(r.ec == std::errc{} && r.ptr == v.data()+v.size(),"Invalid record number");
    return out;
}
inline std::string_view part(std::string_view& v) {
    const auto n = v.find(':');
    require(n != v.npos,"Incomplete managed record");
    auto head = v.substr(0,n);
    v.remove_prefix(n+1);
    return head;
}
inline std::string hex(std::string_view v) {
    static constexpr char digits[]="0123456789abcdef";
    std::string x;
    x.reserve(v.size()*2);
    for (unsigned char c : v) {
        x += digits[c>>4];
        x += digits[c&15];
    }
    return x;
}
inline std::string unhex(std::string_view v) {
    require(!(v.size()%2),"Incomplete record bytes");
    std::string x;
    x.reserve(v.size()/2);
    for (size_t i=0;i<v.size();i+=2) {
        unsigned n=0;
        auto result=std::from_chars(v.data()+i,v.data()+i+2,n,16);
        require(result.ec==std::errc{} && result.ptr==v.data()+i+2,"Invalid managed bytes");
        x+=static_cast<char>(n);
    }
    return x;
}
inline std::string checksum(std::string_view bytes) {
    uint32_t sum=2166136261u;
    for (unsigned char b: bytes) sum=(sum^b)*16777619u;
    return std::to_string(sum);
}
struct Record {
    std::string module,key;
    unsigned version;
    std::string value;
    SMRecord view(uint32_t scope=SM_CHECKPOINT,uint64_t rev=0) const {
        return {module.c_str(),key.c_str(),scope,version,rev,value.data(),static_cast<uint32_t>(value.size())};
    }
};
using Records=std::map<std::pair<std::string,std::string>, Record>;
inline constexpr size_t provider_limit=128*1024, native_limit=65536, chunk_size=96;
inline constexpr size_t hex_limit=256*1024, compact_limit=768*1024;
inline constexpr size_t chunk_count(size_t bytes) { return (bytes+chunk_size-1)/chunk_size; }
inline constexpr size_t base64_size(size_t bytes) { return 4*((bytes+2)/3); }
// Four full provider payloads plus the longest module, key and version fields.
static_assert(4*(base64_size(provider_limit)+64+64+10+4)<=compact_limit);
static_assert(chunk_count(compact_limit)<10000); // at most four index digits
inline std::string base64(std::string_view value) {
    if(value.empty()) return {};
    DWORD length=static_cast<DWORD>(base64_size(value.size())+1);
    std::string result(length,'\0');
    require(CryptBinaryToStringA(reinterpret_cast<const BYTE*>(value.data()),static_cast<DWORD>(value.size()),
            CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,result.data(),&length) && length==result.size()-1,
            "Could not encode provider data.");
    result.resize(length);
    return result;
}
inline std::string unbase64(std::string_view text) {
    if(text.empty()) return {};
    require(text.size()%4==0 && text.size()<=base64_size(provider_limit),"Invalid checkpoint payload length");
    DWORD length=static_cast<DWORD>(text.size()/4*3);
    std::string result(length,'\0');
    require(CryptStringToBinaryA(text.data(),static_cast<DWORD>(text.size()),CRYPT_STRING_BASE64,
            reinterpret_cast<BYTE*>(result.data()),&length,nullptr,nullptr),"Invalid checkpoint payload");
    result.resize(length);
    // Windows also accepts whitespace and alternate padding. Require the exact wire form.
    require(base64(result)==text,"Noncanonical checkpoint payload");
    return result;
}
struct CapacityError : std::runtime_error { using std::runtime_error::runtime_error; };
inline std::string pack_rows(const std::vector<std::string>& rows) {
    std::string bytes;
    for(const auto& row:rows) {
        require(row.size()<128,"Checkpoint row limit");
        bytes+=static_cast<char>(row.size());
        bytes+=row;
    }
    return bytes;
}
struct Snapshot {
    Id profile,play,checkpoint;
    Records records;
    std::vector<std::string> encode(size_t available=native_limit) const {
        require(valid_id(profile)&&valid_id(play)&&valid_id(checkpoint),"Invalid checkpoint identity");
        // Count metadata, padding and the final header before staging any rows.
        size_t legacy=0,compact=0;
        for(const auto& [k,r]:records) {
            require(token(r.module)&&token(r.key)&&r.version&&r.value.size()<=provider_limit,"Invalid provider record");
            const auto fields=r.module.size()+r.key.size()+std::to_string(r.version).size()+4;
            legacy+=fields+2*r.value.size();
            compact+=fields+base64_size(r.value.size());
        }
        const bool v2=legacy>hex_limit || chunk_count(legacy)+1>available;
        const auto bytes=v2?compact:legacy;
        const auto count=chunk_count(bytes)+1;
        if(bytes>compact_limit || count>available) {
            std::string problem=bytes>compact_limit
                ?std::to_string(bytes)+" encoded bytes exceed "+std::to_string(compact_limit)
                :std::to_string(count)+" rows needed, "+std::to_string(available)+" available";
            std::map<std::string,size_t> sizes;
            for(const auto& [k,r]:records) sizes[r.module]+=r.value.size();
            for(const auto& [name,size]:sizes) problem+=". "+name+" "+std::to_string(size)+" bytes";
            throw CapacityError("Checkpoint too large. "+problem+". Reduce pending work or saved items and retry.");
        }
        std::string data;
        data.reserve(bytes);
        for (const auto& [k,r]:records) {
            data+=r.module+":"+r.key+":"+std::to_string(r.version)+":"+(v2?base64(r.value):hex(r.value))+":";
        }
        std::vector<std::string> rows;
        rows.reserve(count);
        for (size_t i=0;i<data.size();i+=chunk_size)
            rows.push_back((v2?"sm_data:2:":"sm_data:1:")+std::to_string(i/chunk_size)+":"+data.substr(i,chunk_size));
        const auto ids=profile+":"+play+":"+checkpoint+":";
        rows.push_back((v2?"sm_save:2:":"sm_save:1:")+ids+checksum((v2?"2:":"")+ids+data));
        return rows;
    }
    std::string packed() const {return pack_rows(encode());}
};
inline bool cash_row(std::string_view text) {
    constexpr std::string_view prefix="cash_control:";
    return text.substr(0,prefix.size())==prefix;
}
inline bool land_row(std::string_view text) {
    return text.substr(0,15)=="land_ownership:"||text.substr(0,15)=="land_job_sites:";
}
inline void import_land(Snapshot& snapshot,const std::vector<std::string_view>& rows) {
    Record legacy{"land_ownership","parcels",1,{}};
    const auto key=std::make_pair(legacy.module,legacy.key);
    for(auto row:rows) {
        // Old native class lists can contain profile titles from unrelated saves.
        if(row.substr(0,15)=="land_ownership:") {
            auto kind=row.substr(15);
            auto tag=kind.substr(0,kind.find(':'));
            if(tag=="profile1"||tag=="resale1"||tag=="title2"||tag=="resale2"||
               tag=="claim2"||tag=="fine1") continue;
        }
        require(land_row(row)&&row.find_first_of("\r\n")==row.npos&&row.find('\0')==row.npos&&
                legacy.value.size()+row.size()+1<provider_limit,"Invalid or oversized legacy land data");
        legacy.value.append(row);
        legacy.value+='\n';
    }
    if(!legacy.value.empty())
        require(snapshot.records.emplace(key,std::move(legacy)).second,"Conflicting parcel checkpoint data");
}
inline bool fleet_row(std::string_view text) {
    constexpr std::string_view prefix="paid_vehicles:";
    return text.substr(0,prefix.size())==prefix;
}
inline void import_fleet(Snapshot& snapshot,const std::vector<std::string_view>& rows) {
    Record legacy{"paid_vehicles","fleet",1,{}};
    const auto key=std::make_pair(legacy.module,legacy.key);
    for(auto row:rows) {
        // These shared class-tree entries belong to the local account, never
        // to a terrain file (or a connecting guest).
        const auto kind=row.substr(sizeof("paid_vehicles:")-1);
        if(kind.substr(0,9)=="profile1:"||kind.substr(0,7)=="group1:"||
           kind.substr(0,8)=="deploy1:"||kind.substr(0,6)=="sold1:") continue;
        if(kind.substr(0,2)=="1:"&&snapshot.records.count(key)) continue;
        require(fleet_row(row)&&row.find_first_of("\r\n")==row.npos&&row.find('\0')==row.npos&&
                legacy.value.size()+row.size()+1<provider_limit,"Invalid or oversized legacy fleet");
        legacy.value.append(row);
        legacy.value+='\n';
    }
    if(!legacy.value.empty())
        require(snapshot.records.emplace(key,std::move(legacy)).second,"Conflicting fleet checkpoint data");
}

// Keep pre-port mission rows out of the native purchase list, even when
// Dynamic Missions is absent. Its provider owns the historical row grammar.
inline void import_missions(Snapshot& snapshot,const std::vector<std::string_view>& rows) {
    if(rows.empty()) return;
    const auto key=std::make_pair(std::string("dynamic_missions"),std::string("state"));
    Record legacy{key.first,key.second,1,{}};
    constexpr std::string_view v1="dynamic_missions:1:", v2="dynamic_missions:2:";
    for(auto row:rows) {
        const bool shared=row.substr(0,v1.size())==v1;
        require((shared||row.substr(0,v2.size())==v2)&&
                row.find_first_of("\r\n")==row.npos&&row.find('\0')==row.npos,
                "Unknown legacy mission data");
        // Version 1 purchase records can recur after a successful import.
        if(shared&&snapshot.records.count(key)) continue;
        require(legacy.value.size()+row.size()+1<provider_limit,"Legacy mission data exceeds the checkpoint limit");
        legacy.value.append(row);
        legacy.value+='\n';
    }
    if(!legacy.value.empty())
        require(snapshot.records.emplace(key,std::move(legacy)).second,"Conflicting mission checkpoint data");
}

struct Decoder {
    std::string header;
    std::map<unsigned,std::string> chunks;
    char format=0;
    bool take(std::string_view row) {
        const auto prefix=row.substr(0,8);
        if(prefix!="sm_save:"&&prefix!="sm_data:") return false;
        require(row.size()>10 && row.size()<128 && (row[8]=='1'||row[8]=='2') && row[9]==':' &&
                (!format||format==row[8]),"Mixed or unsupported checkpoint format");
        format=row[8];
        if(prefix=="sm_save:") {
            require(header.empty(),"Duplicate save header");
            header=row.substr(10);
        } else {
            row.remove_prefix(10);
            auto index=number(part(row));
            const size_t limit=format=='2'?compact_limit:hex_limit;
            require(index<chunk_count(limit) && !row.empty() && row.size()<=chunk_size &&
                    index*chunk_size+row.size()<=limit && chunks.emplace(index,row).second,"Invalid checkpoint chunk");
        }
        return true;
    }
    Snapshot finish() const {
        if (header.empty()&&chunks.empty()) return {};
        Snapshot result;
        std::string_view h(header);
        result.profile=part(h); result.play=part(h); result.checkpoint=part(h);
        std::string data;
        unsigned next=0;
        for(const auto& [index,bytes]:chunks) {
            require(index==next++ && (next==chunks.size()||bytes.size()==chunk_size),"Missing or short managed record chunk");
            data+=bytes;
        }
        require(valid_id(result.profile)&&valid_id(result.play)&&valid_id(result.checkpoint)&&
            checksum((format=='2'?"2:":"")+header.substr(0,header.size()-h.size())+data)==h,"Invalid checkpoint checksum or ID");
        std::string_view v(data);
        while(!v.empty()) {
            Record r;
            r.module=part(v); r.key=part(v); r.version=number(part(v));
            r.value=format=='2'?unbase64(part(v)):unhex(part(v));
            require(token(r.module)&&token(r.key)&&r.version&&r.value.size()<=provider_limit&&result.records.emplace(
                std::make_pair(r.module,r.key),r).second,"Invalid or duplicate provider record");
        }
        return result;
    }
};
// Locate the request for routing only. A header cannot confirm a save.
inline Snapshot identify(std::string_view data) {
    Snapshot s;
    for(auto off=data.find("sm_save:",1);off!=data.npos;off=data.find("sm_save:",off+1)) {
        const size_t n=static_cast<unsigned char>(data[off-1]);
        if(n<110||n>=128||off+n>data.size()) continue;
        auto text=data.substr(off,n);
        require(s.play.empty()&&(text.substr(0,10)=="sm_save:1:"||text.substr(0,10)=="sm_save:2:"),"Ambiguous Save Manager marker");
        text.remove_prefix(10);
        s.profile=part(text); s.play=part(text); s.checkpoint=part(text);
        require(valid_id(s.profile)&&valid_id(s.play)&&valid_id(s.checkpoint),"Malformed save identity");
        number(text);
    }
    return s;
}
// The native string list is embedded in a binary terrain file. Decode the
// length-prefixed manager rows using the same checks as the load hook. Keep
// the framing too, so even a valid replacement checksum cannot change a save.
inline Snapshot verify_rows(std::string_view bytes,std::string_view expected) {
    Decoder decoder;
    std::string packed;
    for(auto pos=bytes.find("sm_");pos!=bytes.npos;) {
        const auto tag=bytes.substr(pos,8);
        if(tag!="sm_data:"&&tag!="sm_save:") {
            pos=bytes.find("sm_",pos+3);
            continue;
        }
        require(pos>0,"Missing checkpoint row length");
        const auto n=static_cast<unsigned char>(bytes[pos-1]);
        require(n>=10&&n<128&&n<=bytes.size()-pos&&decoder.take(bytes.substr(pos,n)),
                "Invalid or truncated checkpoint row");
        packed.append(bytes.substr(pos-1,n+1));
        pos=bytes.find("sm_",pos+n);
    }
    auto snapshot=decoder.finish();
    require(!snapshot.play.empty(),"Missing managed checkpoint data");
    // Older pending saves predate the staged copy. Require a complete,
    // checksummed, canonically encoded record set for those as well.
    require(expected.empty()?packed==snapshot.packed():packed==expected,
            "Checkpoint differs from the collected provider data");
    return snapshot;
}
inline std::string checkpoint_tail(const fs::path& file) {
    if(!fs::is_regular_file(fs::symlink_status(file))) return {};
    std::ifstream input(file,std::ios::binary);
    char header[8];
    if(!input.read(header,8)||std::string_view(header,8)!="DIGSAVEG") return {};
    // Leave the same room for native data after even a maximum-sized snapshot.
    constexpr size_t tail_limit=1024*1024+(chunk_count(compact_limit)+1)*128;
    const auto n=std::min<uintmax_t>(fs::file_size(file),tail_limit);
    input.seekg(-static_cast<std::streamoff>(n),std::ios::end);
    std::string tail(static_cast<size_t>(n),'\0');
    if(!input.read(tail.data(),n)) return {};
    return tail;
}
inline Snapshot disk_identity(const fs::path& file) {
    return identify(checkpoint_tail(file));
}
}
