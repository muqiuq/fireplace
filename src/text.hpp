#pragma once

#include <string>

// Count Unicode scalar values, rejecting malformed UTF-8 before it gets
// anywhere near the system text renderer.
inline int visibleLength(const std::string& text,int limit) {
    int count=0;
    bool visible=false;
    for (size_t i=0; i<text.size();) {
        unsigned char lead=text[i++];
        if (++count>limit || lead<32 || lead>=245 || (lead>=128 && lead<194)) return 0;
        int extra=lead<128 ? 0 : lead<224 ? 1 : lead<240 ? 2 : 3;
        unsigned cp=extra ? lead & (63>>extra) : lead;
        for (int j=0; j<extra; ++j) {
            if (i==text.size() || (text[i]&192)!=128) return 0;
            cp=(cp<<6)|(text[i++]&63);
        }
        if ((extra==2 && cp<0x800) || (extra==3 && cp<0x10000) ||
            (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff || (cp>=127 && cp<160)
            || cp==0x2028 || cp==0x2029) return 0;
        if (cp>32 && cp!=160 && !(cp>=0x2000 && cp<=0x200f)) visible=true;
    }
    return visible ? count : 0;
}

// Make text from files or child processes safe to store and display. Invalid
// UTF-8 becomes U+FFFD. Terminal escape sequences and control characters are
// dropped, except tabs and (optionally) newlines.
inline std::string cleanText(const std::string& text,bool newlines=false) {
    std::string out;
    out.reserve(text.size());
    for (size_t i=0; i<text.size();) {
        unsigned char lead=text[i];
        if (lead==27) {
            ++i;
            if (i<text.size() && text[i]=='[') {
                ++i;
                while (i<text.size() && !(text[i]>='@' && text[i]<='~')) ++i;
                if (i<text.size()) ++i;
            } else if (i<text.size()) ++i;
            continue;
        }
        if (lead<128) {
            ++i;
            if (lead>=32 && lead!=127) out+=char(lead);
            else if (lead=='\t' || (newlines && lead=='\n')) out+=char(lead);
            continue;
        }
        int extra=lead>=194 && lead<224 ? 1 : lead>=224 && lead<240 ? 2 : lead>=240 && lead<245 ? 3 : -1;
        unsigned cp=extra>0 ? lead&(63>>extra) : 0;
        bool ok=extra>0 && i+extra<text.size();
        for (int j=1; ok && j<=extra; ++j) {
            unsigned char next=text[i+j];
            if ((next&192)!=128) ok=false;
            else cp=(cp<<6)|(next&63);
        }
        if (ok && ((extra==2 && cp<0x800) || (extra==3 && cp<0x10000) ||
                   (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff)) ok=false;
        if (!ok) {
            out+="\xEF\xBF\xBD";
            ++i;
            continue;
        }
        if (cp==0x2028 || cp==0x2029) out+=' ';
        else if (cp>=128 && cp<160) {}
        else out.append(text,i,extra+1);
        i+=extra+1;
    }
    return out;
}

// Shorten text to at most `limit` bytes without splitting a UTF-8 sequence.
inline std::string truncateUtf8(std::string text,size_t limit) {
    if (text.size()<=limit) return text;
    size_t end=limit;
    while (end>0 && (static_cast<unsigned char>(text[end])&192)==128) --end;
    text.resize(end);
    return text;
}

// A filename stem for a downloaded title. With the extension it stays within
// 240 characters and never starts with a dot.
inline std::string safeFileName(const std::string& title,const std::string& extension) {
    auto name=cleanText(title);
    for (auto& c:name) {
        if (c=='/' || c=='\\' || c==':') c='-';
        else if (c=='\t') c=' ';
    }
    auto first=name.find_first_not_of(" .");
    name=first==std::string::npos ? std::string{} : name.substr(first);
    name=truncateUtf8(name,200);
    while (!name.empty() && name.back()==' ') name.pop_back();
    if (name.empty() || !visibleLength(name+extension,240)) name="Download";
    return name;
}

// A JSON string literal for arbitrary text. Unlike std::quoted, this escapes
// control characters, so metadata and process output cannot break the JSON.
inline std::string jsonString(const std::string& text) {
    auto clean=cleanText(text,true);
    std::string out="\"";
    for (unsigned char c:clean) {
        if (c=='"' || c=='\\') {
            out+='\\';
            out+=char(c);
        } else if (c<32) {
            constexpr char hex[]="0123456789abcdef";
            out+="\\u00";
            out+=hex[c>>4];
            out+=hex[c&15];
        } else out+=char(c);
    }
    return out+'"';
}
