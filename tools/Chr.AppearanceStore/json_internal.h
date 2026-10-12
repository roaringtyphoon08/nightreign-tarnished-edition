#pragma once
#include "appearance_store.h"
#include <charconv>
#include <string_view>
#include <vector>

namespace chr::appearance::detail {
struct Json {
    enum Kind {Null,Boolean,Integer,String,Array,Object} kind=Null;
    bool boolean{};std::int64_t integer{};std::string string;
    std::vector<Json> array;std::map<std::string,Json> object;
    static Json Text(std::string x){Json j;j.kind=String;j.string=std::move(x);return j;}
    static Json Number(std::int64_t x){Json j;j.kind=Integer;j.integer=x;return j;}
    static Json List(std::vector<Json> x){Json j;j.kind=Array;j.array=std::move(x);return j;}
    static Json Dict(std::map<std::string,Json> x){Json j;j.kind=Object;j.object=std::move(x);return j;}
};
inline void Require(bool yes,const std::string& message){if(!yes)throw Error(message);}
inline void Utf8(std::string& out,std::uint32_t c){
    Require(c<=0x10ffff && !(c>=0xd800 && c<=0xdfff),"Invalid Unicode scalar");
    if(c<0x80)out.push_back(static_cast<char>(c));
    else if(c<0x800){out.push_back(static_cast<char>(0xc0|(c>>6)));out.push_back(static_cast<char>(0x80|(c&63)));}
    else if(c<0x10000){out.push_back(static_cast<char>(0xe0|(c>>12)));out.push_back(static_cast<char>(0x80|((c>>6)&63)));out.push_back(static_cast<char>(0x80|(c&63)));}
    else{out.push_back(static_cast<char>(0xf0|(c>>18)));out.push_back(static_cast<char>(0x80|((c>>12)&63)));out.push_back(static_cast<char>(0x80|((c>>6)&63)));out.push_back(static_cast<char>(0x80|(c&63)));}
}
inline std::uint32_t Codepoint(std::string_view s,std::size_t& i){
    Require(i<s.size(),"Truncated UTF8");auto c=static_cast<unsigned char>(s[i++]);
    if(c<128)return c;
    unsigned n;std::uint32_t v,min;
    if(c>=0xc2&&c<=0xdf){n=1;v=c&31;min=0x80;}
    else if(c>=0xe0&&c<=0xef){n=2;v=c&15;min=0x800;}
    else if(c>=0xf0&&c<=0xf4){n=3;v=c&7;min=0x10000;}
    else throw Error("Invalid UTF8 prefix");
    while(n--){Require(i<s.size(),"Truncated UTF8");auto b=static_cast<unsigned char>(s[i++]);Require((b&0xc0)==0x80,"Invalid UTF8 continuation");v=(v<<6)|(b&63);}
    Require(v>=min&&v<=0x10ffff&&!(v>=0xd800&&v<=0xdfff),"Invalid UTF8 scalar");return v;
}
class Parser {
    std::string_view s;std::size_t p=0;
    void Ws(){while(p<s.size()&&(s[p]==' '||s[p]=='\n'||s[p]=='\r'||s[p]=='\t'))++p;}
    char Take(){Require(p<s.size(),"Truncated JSON");return s[p++];}
    std::uint32_t Hex(){std::uint32_t x=0;for(int i=0;i<4;++i){char c=Take();unsigned n;if(c>='0'&&c<='9')n=c-'0';else if(c>='a'&&c<='f')n=c-'a'+10;else if(c>='A'&&c<='F')n=c-'A'+10;else throw Error("Invalid JSON Unicode escape");x=(x<<4)|n;}return x;}
    std::string String(){
        Require(Take()=='"',"Expected JSON string");std::string out;
        for(;;){Require(p<s.size(),"Unterminated JSON string");unsigned char c=static_cast<unsigned char>(s[p]);
            if(c=='"'){++p;return out;}Require(c>=32,"Unescaped JSON control character");
            if(c!='\\'){auto cp=Codepoint(s,p);Utf8(out,cp);continue;}
            ++p;char e=Take();if(e=='"'||e=='\\'||e=='/')out.push_back(e);
            else if(e=='b')out.push_back('\b');else if(e=='f')out.push_back('\f');else if(e=='n')out.push_back('\n');else if(e=='r')out.push_back('\r');else if(e=='t')out.push_back('\t');
            else if(e=='u'){auto cp=Hex();if(cp>=0xd800&&cp<=0xdbff){Require(Take()=='\\'&&Take()=='u',"Unpaired JSON surrogate");auto lo=Hex();Require(lo>=0xdc00&&lo<=0xdfff,"Unpaired JSON surrogate");cp=0x10000+((cp-0xd800)<<10)+(lo-0xdc00);}Utf8(out,cp);}
            else throw Error("Invalid JSON escape");
        }
    }
    Json Value(unsigned depth){
        Require(depth<32,"JSON nesting exceeds32");Ws();Require(p<s.size(),"Truncated JSON");char c=s[p];
        if(c=='"')return Json::Text(String());
        if(c=='{'||c=='['){++p;Json j;j.kind=c=='{'?Json::Object:Json::Array;Ws();char end=c=='{'?'}':']';if(p<s.size()&&s[p]==end){++p;return j;}
            for(;;){Ws();if(c=='{'){auto key=String();Ws();Require(Take()==':',"Expected JSON colon");auto value=Value(depth+1);Require(j.object.emplace(std::move(key),std::move(value)).second,"Duplicate JSON key");}else j.array.push_back(Value(depth+1));
                Ws();char next=Take();if(next==end)return j;Require(next==',',"Expected JSON separator");}
        }
        for(auto word:{std::string_view("null"),std::string_view("true"),std::string_view("false")})if(s.substr(p,word.size())==word){p+=word.size();Json j;if(word!="null"){j.kind=Json::Boolean;j.boolean=word=="true";}return j;}
        auto start=p;if(s[p]=='-')++p;Require(p<s.size()&&s[p]>='0'&&s[p]<='9',"Expected integer JSON value");
        if(s[p]=='0')++p;else while(p<s.size()&&s[p]>='0'&&s[p]<='9')++p;
        std::int64_t number{};auto result=std::from_chars(s.data()+start,s.data()+p,number);
        Require(result.ec==std::errc()&&result.ptr==s.data()+p,"JSON integer overflow");return Json::Number(number);
    }
public:
    explicit Parser(std::string_view value):s(value){Require(s.size()<=MaximumStoreBytes,"JSON exceeds1MiB");if(s.substr(0,3)=="\xef\xbb\xbf")p=3;}
    Json Parse(){auto j=Value(0);Ws();Require(p==s.size(),"Trailing JSON/unsupported noninteger number");return j;}
};
inline void EscapeHex(std::string& out,std::uint32_t cp){const char* h="0123456789abcdef";out+="\\u";for(int shift=12;shift>=0;shift-=4)out.push_back(h[(cp>>shift)&15]);}
inline std::string Quote(const std::string& s){
    std::string out="\"";std::size_t p=0;while(p<s.size()){auto c=Codepoint(s,p);
        switch(c){case '"':out+="\\\"";break;case '\\':out+="\\\\";break;case '\b':out+="\\b";break;case '\f':out+="\\f";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;
        default:if(c>=32&&c<=126)out.push_back(static_cast<char>(c));else if(c<=0xffff)EscapeHex(out,c);else{c-=0x10000;EscapeHex(out,0xd800+(c>>10));EscapeHex(out,0xdc00+(c&1023));}}
    }out+='"';return out;
}
inline std::string Dump(const Json& j){
    switch(j.kind){case Json::Null:return "null";case Json::Boolean:return j.boolean?"true":"false";case Json::Integer:return std::to_string(j.integer);case Json::String:return Quote(j.string);
    case Json::Array:{std::string o="[";bool first=true;for(const auto& v:j.array){if(!first)o+=',';first=false;o+=Dump(v);}return o+"]";}
    case Json::Object:{std::string o="{";bool first=true;for(const auto& [k,v]:j.object){if(!first)o+=',';first=false;o+=Quote(k)+":"+Dump(v);}return o+"}";}}
    throw Error("Invalid JSON state");
}
inline void Keys(const Json& j,std::initializer_list<const char*> keys){Require(j.kind==Json::Object&&j.object.size()==keys.size(),"Unsupported object schema");for(auto key:keys)Require(j.object.count(key)==1,std::string("Missing field: ")+key);}
inline const Json& Field(const Json& j,const char* key){Require(j.kind==Json::Object,"Expected object");auto i=j.object.find(key);Require(i!=j.object.end(),std::string("Missing field: ")+key);return i->second;}
inline std::string Text(const Json& j){Require(j.kind==Json::String,"Expected string");return j.string;}
inline std::int64_t Number(const Json& j,std::int64_t lo,std::int64_t hi){Require(j.kind==Json::Integer&&j.integer>=lo&&j.integer<=hi,"Integer value outside schema range");return j.integer;}
inline bool Space(std::uint32_t c){return c==32||c==0x85||c==0xa0||c==0x1680||(c>=0x2000&&c<=0x200a)||c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000;}
inline void HumanText(const std::string& x,std::size_t max){std::size_t p=0,count=0;bool nonspace=false;while(p<x.size()){auto c=Codepoint(x,p);Require(c>=32&&c!=127,"Text contains control character");++count;if(!Space(c))nonspace=true;}Require(count&&count<=max&&nonspace,"Text empty or exceeds schema length");}
inline bool LowerHex(const std::string& x,std::size_t n){if(x.size()!=n)return false;for(auto c:x)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;return true;}
inline void Uuid(const std::string& x){Require(x.size()==36&&x[8]=='-'&&x[13]=='-'&&x[18]=='-'&&x[23]=='-',"Invalid slot UUID");std::string plain;for(char c:x)if(c!='-')plain+=c;Require(LowerHex(plain,32)&&plain!=std::string(32,'0'),"Invalid slot UUID");}
}
