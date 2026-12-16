#pragma once
#include <charconv>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lab::importers {
struct XmlTag {
    std::string name;
    std::map<std::string,std::string> attrs;
    bool closing=false;
    bool selfClosing=false;
    std::string text; // intervening text preceding this tag
    std::string attr(const std::string& key) const {
        const auto it=attrs.find(key);
        return it==attrs.end() ? std::string{} : it->second;
    }
};

// Pull reader for the educational XML formats, not a validating XML processor.
// UTF-8/ASCII input must outlive the reader. No DTD, external entities, XInclude,
// evaluation of processing instructions, network, or file access.
class XmlPull {
    using View=std::string_view;
    View rest;
    std::vector<std::string> stack;
    std::size_t events{};
    bool rootSeen{};
    static constexpr View whitespace=" \r\n\t";

    static void require(bool ok) {
        if (!ok) throw std::runtime_error("Malformed, unsafe or oversized XML");
    }
    void spaces() {
        const auto n=rest.find_first_not_of(whitespace);
        rest.remove_prefix(n==View::npos ? rest.size() : n);
    }
    View through(View terminator) {
        const auto n=rest.find(terminator);
        require(n!=View::npos);
        const auto result=rest.substr(0,n);
        rest.remove_prefix(n+terminator.size());
        return result;
    }
    std::string name() {
        std::size_t n=0;
        for (unsigned char c:rest) {
            if (!(c=='_' || c==':' || (c>='A' && c<='Z') || (c>='a' && c<='z') ||
                  c>=128 || (n && (c=='.' || c=='-' || (c>='0' && c<='9'))))) break;
            ++n;
        }
        require(n && n<=512);
        std::string result(rest.substr(0,n));
        rest.remove_prefix(n);
        return result;
    }
    static void appendCode(std::string& s, unsigned c) {
        require(c==9 || c==10 || c==13 || (c>=32 && c<=0x10ffff &&
                !(c>=0xd800 && c<=0xdfff) && c!=0xffff && c!=0xfffe));
        if (c<128) { s+=static_cast<char>(c); return; }
        const int count=c<0x800?1:c<0x10000?2:3;
        s+=static_cast<char>((count==1?0xc0:count==2?0xe0:0xf0) | (c>>(6*count)));
        for (int i=count-1;i>=0;--i) s+=static_cast<char>(0x80 | ((c>>(6*i))&63));
    }
    static std::string unescape(View text) {
        std::string out;
        for (;;) {
            auto n=text.find('&');
            out+=text.substr(0,n);
            if (n==View::npos) break;
            text.remove_prefix(n+1);
            n=text.find(';');
            require(n>0 && n<=12);
            auto code=text.substr(0,n);
            text.remove_prefix(n+1);
            if (code=="amp") out+='&';
            else if (code=="lt") out+='<';
            else if (code=="gt") out+='>';
            else if (code=="quot") out+='"';
            else if (code=="apos") out+='\'';
            else {
                require(code.front()=='#');
                const bool hex=code.starts_with("#x");
                code.remove_prefix(hex?2:1);
                unsigned value{};
                const auto end=code.data()+code.size();
                const auto r=std::from_chars(code.data(),end,value,hex?16:10);
                require(r.ec==std::errc{} && r.ptr==end);
                appendCode(out,value);
            }
        }
        return out;
    }
public:
    explicit XmlPull(View xml):rest(xml) {
        require(rest.size()<=(128u<<20));
        for (unsigned char c:rest) require(c>=32 || c==9 || c==10 || c==13);
        if (rest.starts_with("\xef\xbb\xbf")) rest.remove_prefix(3);
    }
    bool next(XmlTag& tag) {
        tag={};
        while (!rest.empty()) {
            const auto n=rest.find('<');
            const auto plain=rest.substr(0,n);
            if (stack.empty()) require(plain.find_first_not_of(whitespace)==View::npos);
            else tag.text+=unescape(plain);
            if (n==View::npos) { rest={}; break; }
            rest.remove_prefix(n+1);
            if (rest.starts_with("!--")) {
                rest.remove_prefix(3);
                require(through("-->").find("--")==View::npos);
                continue;
            }
            if (rest.starts_with("![" "CDATA[")) {
                require(!stack.empty());
                rest.remove_prefix(8);
                tag.text+=through("]]>");
                continue;
            }
            if (rest.starts_with('?')) {
                rest.remove_prefix(1);
                through("?>");
                continue;
            }
            require(++events<=8000000 && !rest.empty() && rest.front()!='!');
            if (rest.front()=='/') {
                rest.remove_prefix(1);
                tag.closing=true;
                tag.name=name();
                spaces();
                require(rest.starts_with('>') && !stack.empty() && stack.back()==tag.name);
                stack.pop_back();
                rest.remove_prefix(1);
                return true;
            }
            require(!stack.empty() || !rootSeen);
            rootSeen=true;
            tag.name=name();
            for (;;) {
                const auto before=rest.size();
                spaces();
                if (rest.starts_with("/>")) {
                    rest.remove_prefix(2);
                    tag.selfClosing=true;
                    return true;
                }
                if (rest.starts_with('>')) {
                    require(stack.size()<256);
                    stack.push_back(tag.name);
                    rest.remove_prefix(1);
                    return true;
                }
                require(before!=rest.size() && tag.attrs.size()<1024);
                auto key=name();
                spaces();
                require(rest.starts_with('='));
                rest.remove_prefix(1);
                spaces();
                require(rest.starts_with('"') || rest.starts_with('\''));
                const auto quote=rest.substr(0,1);
                rest.remove_prefix(1);
                const auto raw=through(quote);
                require(raw.find('<')==View::npos && raw.size()<=(32u<<20));
                require(tag.attrs.emplace(std::move(key),unescape(raw)).second);
            }
        }
        require(stack.empty() && rootSeen);
        return false;
    }
};
}
