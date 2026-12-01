// Chimera - text layers (see text.h)
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "text.h"
#include "stylewarp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cwctype>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <locale>
#endif

namespace fs = std::filesystem;

// Rust char::is_alphanumeric uses Unicode properties; the C locale does not classify non-ASCII
// letters. Ask Windows' Unicode tables on this platform and use the user's Unicode locale elsewhere.
static bool unicodeAlphanumeric(uint32_t cp) {
#ifdef _WIN32
    wchar_t units[2]; int count=1;
    if(cp<=0xffff) units[0]=(wchar_t)cp;
    else { cp-=0x10000; units[0]=(wchar_t)(0xd800+(cp>>10)); units[1]=(wchar_t)(0xdc00+(cp&0x3ff)); count=2; }
    WORD types[2]={};
    if(!GetStringTypeW(CT_CTYPE1,units,count,types))return false;
    for(int i=0;i<count;++i)if(types[i]&(C1_ALPHA|C1_DIGIT))return true;
    return false;
#else
    if(cp>static_cast<uint32_t>(WCHAR_MAX))return false;
    static const std::locale unicodeLocale("");
    return std::use_facet<std::ctype<wchar_t>>(unicodeLocale).is(std::ctype_base::alnum,(wchar_t)cp);
#endif
}
static bool unicodeLowercase(uint32_t cp){
#ifdef _WIN32
    wchar_t units[2];int count=1;
    if(cp<=0xffff)units[0]=(wchar_t)cp;
    else{cp-=0x10000;units[0]=(wchar_t)(0xd800+(cp>>10));units[1]=(wchar_t)(0xdc00+(cp&0x3ff));count=2;}
    WORD types[2]={};if(!GetStringTypeW(CT_CTYPE1,units,count,types))return false;
    for(int i=0;i<count;++i)if(types[i]&C1_LOWER)return true;
    return false;
#else
    return cp<=static_cast<uint32_t>(WCHAR_MAX)&&std::towlower((wchar_t)cp)!=(wchar_t)cp;
#endif
}

// after PhotoCraft (crates/text/src/layout/navigate.rs word_boundary): skip separators then
// consume the adjacent alphanumeric run, counting Unicode code points rather than UTF-8 bytes.
static uint32_t utf8CodePoint(const std::string& text,size_t i,size_t& bytes);
size_t textWordBoundary(const std::string& text, size_t index, bool forward) {
    std::vector<std::pair<size_t, uint32_t>> chars;
    for (size_t i=0; i<text.size();) {
        const size_t start=i; const unsigned char c=static_cast<unsigned char>(text[i++]); uint32_t cp=c;
        if (c>=0xF0 && i+2<text.size()) { cp=(c&7u)<<18; cp|=(static_cast<unsigned char>(text[i++])&63u)<<12; cp|=(static_cast<unsigned char>(text[i++])&63u)<<6; cp|=static_cast<unsigned char>(text[i++])&63u; }
        else if (c>=0xE0 && i+1<text.size()) { cp=(c&15u)<<12; cp|=(static_cast<unsigned char>(text[i++])&63u)<<6; cp|=static_cast<unsigned char>(text[i++])&63u; }
        else if (c>=0xC0 && i<text.size()) { cp=(c&31u)<<6; cp|=static_cast<unsigned char>(text[i++])&63u; }
        chars.push_back({start,cp});
    }
    size_t i=std::min(index,chars.size());
    if(forward) { while(i<chars.size()&&!unicodeAlphanumeric(chars[i].second))++i; while(i<chars.size()&&unicodeAlphanumeric(chars[i].second))++i; }
    else { while(i>0&&!unicodeAlphanumeric(chars[i-1].second))--i; while(i>0&&unicodeAlphanumeric(chars[i-1].second))--i; }
    return i;
}
std::pair<size_t,size_t> textWordSelection(const std::string& text,size_t caret){
    std::vector<uint32_t> chars;
    for(size_t i=0;i<text.size();){size_t bytes=1;const uint32_t cp=utf8CodePoint(text,i,bytes);chars.push_back(cp);i+=bytes;}
    size_t a=std::min(caret,chars.size()),b=a;
    while(a>0&&unicodeAlphanumeric(chars[a-1]))--a;
    while(b<chars.size()&&unicodeAlphanumeric(chars[b]))++b;
    return {a,b};
}

static uint32_t utf8CodePoint(const std::string& text,size_t i,size_t& bytes){
    const unsigned char c=(unsigned char)text[i];bytes=1;
    if((c&0xe0)==0xc0&&i+1<text.size()){bytes=2;return ((c&0x1f)<<6)|((unsigned char)text[i+1]&0x3f);}
    if((c&0xf0)==0xe0&&i+2<text.size()){bytes=3;return ((c&0x0f)<<12)|(((unsigned char)text[i+1]&0x3f)<<6)|((unsigned char)text[i+2]&0x3f);}
    if((c&0xf8)==0xf0&&i+3<text.size()){bytes=4;return ((c&7)<<18)|(((unsigned char)text[i+1]&0x3f)<<12)|(((unsigned char)text[i+2]&0x3f)<<6)|((unsigned char)text[i+3]&0x3f);}
    return c;
}
static size_t utf8Length(uint32_t cp){return cp<0x80?1:cp<0x800?2:cp<0x10000?3:4;}
// after PhotoCraft (crates/text/src/layout/shaping.rs push_cased): use the Unicode uppercase
// mapping only when it occupies the same UTF-8 byte length as the source character.
static std::vector<uint32_t> uppercaseCodePoints(uint32_t cp){
    const uint32_t original=cp;
    if(cp==0x00df)return {'S','S'};
#ifdef _WIN32
    wchar_t input[2];int inputLength=1;
    if(cp<=0xffff)input[0]=(wchar_t)cp;
    else{cp-=0x10000;input[0]=(wchar_t)(0xd800+(cp>>10));input[1]=(wchar_t)(0xdc00+(cp&0x3ff));inputLength=2;}
    wchar_t output[8]{};const int outputLength=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,input,inputLength,output,8,nullptr,nullptr,0);
    if(outputLength<=0)return {original};
    std::vector<uint32_t> result;
    for(int i=0;i<outputLength;++i){uint32_t value=(uint16_t)output[i];if(value>=0xd800&&value<=0xdbff&&i+1<outputLength){const uint32_t low=(uint16_t)output[++i];value=0x10000+((value-0xd800)<<10)+(low-0xdc00);}result.push_back(value);}
    return result.empty()?std::vector<uint32_t>{original}:result;
#else
    if(cp>static_cast<uint32_t>(WCHAR_MAX))return {cp};
    return {(uint32_t)std::towupper((wchar_t)cp)};
#endif
}
static bool quoteOpensAfter(uint32_t c){
    const bool ws=(c>=9&&c<=13)||c==32||c==0x85||c==0xa0||c==0x1680||(c>=0x2000&&c<=0x200a)||c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000;
    return !c||ws||c=='('||c=='['||c=='{'||c=='-'||c==0x2013||c==0x2014;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs smart_quotes): map one typed quote in its left context.
uint32_t textSmartQuoteCharacter(uint32_t previous,uint32_t character){
    if(character=='"')return quoteOpensAfter(previous)?0x201c:0x201d;
    if(character=='\'')return quoteOpensAfter(previous)?0x2018:0x2019;
    return character;
}
static std::string mapSmartQuotes(const std::string& text,uint32_t previous){
    std::string out; out.reserve(text.size());
    for(size_t i=0;i<text.size();) {
        const unsigned char c=(unsigned char)text[i];
        if(c=='"'||c=='\''){
            previous=textSmartQuoteCharacter(previous,c);
            if(c=='"')out+=previous==0x201c?"\xe2\x80\x9c":"\xe2\x80\x9d";
            else out+=previous==0x2018?"\xe2\x80\x98":"\xe2\x80\x99";
            ++i;continue;
        }
        size_t n=1;const uint32_t cp=utf8CodePoint(text,i,n);
        out.append(text,i,n);previous=cp;i+=n;
    }
    return out;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs smart_quotes): quotes open after
// whitespace, brackets, or hyphens/dashes; elsewhere they close. Existing UTF-8 stays unchanged.
std::string textSmartQuotes(const std::string& text){return mapSmartQuotes(text,0);}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs insert_typed): pasted text is not rewritten.
std::string textSmartQuotesTyped(const std::string& prefix,const std::string& typed){
    uint32_t previous=0;
    for(size_t i=0;i<prefix.size();){size_t n=1;previous=utf8CodePoint(prefix,i,n);i+=n;}
    return mapSmartQuotes(typed,previous);
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/defaults.rs type_unit): points are the
// model unit, pixels follow document resolution, and millimetres remain physical units.
TextUnit textUnit(int units, float dpi) {
    const float safeDpi=std::isfinite(dpi)?std::max(1.0f,dpi):72.0f;
    if(units==1) return {safeDpi/72.0f,"px"};
    if(units==2) return {25.4f/72.0f,"mm"};
    return {1.0f,"pt"};
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool.rs note_recent_font): the newest selection
// leads, duplicates are removed, and a zero cap disables the history list.
void trimRecentFonts(std::vector<std::string>& recent, size_t cap) {
    if(recent.size()>cap) recent.resize(cap);
}
void noteRecentFont(std::vector<std::string>& recent, const std::string& font, size_t cap) {
    recent.erase(std::remove(recent.begin(),recent.end(),font),recent.end());
    if(cap==0) { recent.clear(); return; }
    recent.insert(recent.begin(),font);
    trimRecentFonts(recent,cap);
}

std::string Text::save() const {
    // Text settings and a path's editable Bezier knots live together in the project layer.
    auto hex = [](const std::string& s) { std::string o; char b[3]; for (unsigned char c : s) { snprintf(b, sizeof b, "%02x", c); o += b; } return o.empty() ? std::string("-") : o; };
    Shape pathShape; pathShape.kind = SHAPE_PATH; pathShape.path = path;
    const std::string pathData = (pathText || areaText) ? pathShape.save() : std::string();
    char b[256];
    snprintf(b, sizeof b, " %g %g %g %d %d %g %g %g %g %g %g %g %g %d %d %g", size, x, y, align, vertical ? 1 : 0, tracking, leading, boxWidth, boxHeight, scaleX, scaleY, rotation, pathStart, pathText ? 1 : 0, pathFlip ? 1 : 0, pathEnd);
    std::string runData, paraData;
    for (const TextRun& r : runs) {
        std::string featStr;
        for (const FontFeature& f : r.style.features) {
            if (!featStr.empty()) featStr += '|';
            featStr += f.tag + ":" + std::to_string(f.value);
        }
        char q[256]; snprintf(q, sizeof q, "%zu,%g,%g,%g,%g,%g,%g,%d,%d,%d,%d,%d,%g,%d,%d,%d,", r.bytes, r.style.size, r.style.tracking, r.style.leading,
            r.style.baselineShift, r.style.horizontalScale, r.style.verticalScale, r.style.bold, r.style.italic, r.style.underline, r.style.strikethrough, r.style.kerningOff, r.style.kern, (int)r.style.caps,
            r.style.ligatures ? 1 : 0, r.style.discretionaryLigatures ? 1 : 0);
        runData += q + hex(r.style.font) + "," + hex(featStr) + ";";
    }
    for (const ParagraphRun& r : paragraphs) { char q[200]; snprintf(q, sizeof q, "%zu,%d,%g,%g,%g,%g,%g,%g,%d;", r.bytes, r.style.align, r.style.firstIndent, r.style.startIndent, r.style.endIndent, r.style.spaceBefore, r.style.spaceAfter, r.style.autoLeading, (int)r.style.direction); paraData += q; }
    char wb[220];
    snprintf(wb, sizeof wb, " %g %g %g %d %d %d %d", warpBend, warpHDistort, warpVDistort, warpHorizontal ? 1 : 0, areaText ? 1 : 0, areaEvenOdd ? 1 : 0, (int)antiAlias);
    return "text10 " + hex(str) + " " + hex(font) + " " + hex(pathData) + b + " " + hex(runData) + " " + hex(paraData) + " " + hex(warpStyle) + wb;
}
bool Text::load(const std::string& blob) {
    auto unhex = [](const std::string& h) { std::string o; if (h.empty() || h[0] == '-') return o; for (size_t i = 0; i + 1 < h.size(); i += 2) { char b[3] = {h[i], h[i + 1], 0}; o += (char)strtol(b, nullptr, 16); } return o; };
    std::string version, textHex, fontHex; int al = 0, v = 0;
    warpStyle = "warpNone"; warpBend = warpHDistort = warpVDistort = 0; warpHorizontal = true;
    areaText = false; areaEvenOdd = false;
    antiAlias = TextAntiAlias::Smooth;
    if (blob.rfind("text10 ", 0) == 0 || blob.rfind("text9 ", 0) == 0 || blob.rfind("text8 ", 0) == 0 || blob.rfind("text7 ", 0) == 0 || blob.rfind("text6 ", 0) == 0 || blob.rfind("text5 ", 0) == 0 || blob.rfind("text4 ", 0) == 0 || blob.rfind("text3 ", 0) == 0 || blob.rfind("text2 ", 0) == 0) {
        const bool v10 = blob.rfind("text10 ", 0) == 0;
        const bool v9 = v10 || blob.rfind("text9 ", 0) == 0;
        const bool v8 = v9 || blob.rfind("text8 ", 0) == 0;
        const bool v7 = v8 || blob.rfind("text7 ", 0) == 0;
        const bool v6 = v7 || blob.rfind("text6 ", 0) == 0;
        const bool v5 = v6 || blob.rfind("text5 ", 0) == 0;
        const bool v4 = v5 || blob.rfind("text4 ", 0) == 0;
        const bool v3 = v4 || blob.rfind("text3 ", 0) == 0;
        std::string pathHex; int onPath = 0, flipped = 0;
        std::istringstream in(blob);
        if (!(in >> version >> textHex >> fontHex >> pathHex >> size >> x >> y >> al >> v >> tracking >> leading >> boxWidth >> boxHeight >> scaleX >> scaleY >> rotation >> pathStart >> onPath >> flipped)) return false;
        if (!(in >> pathEnd)) pathEnd = -1;
        pathText = onPath != 0; pathFlip = flipped != 0; path.clear();
        const std::string pathData = unhex(pathHex);
        if (!pathData.empty()) { Shape shape; if (!shape.load(pathData) || shape.kind != SHAPE_PATH) return false; path = std::move(shape.path); }
        runs.clear(); paragraphs.clear();
        if (v3) {
            std::string rh, ph; if (!(in >> rh >> ph)) return false;
            std::istringstream ri(unhex(rh)); std::string item;
            while (std::getline(ri, item, ';')) { if (item.empty()) continue; std::istringstream fields(item); TextRun r; std::string fhex; int bo=0,it=0,un=0,st=0; char comma;
                int ko=0,caps=0,lig=1,dlig=0;
                if (!(fields >> r.bytes >> comma >> r.style.size >> comma >> r.style.tracking >> comma >> r.style.leading >> comma >> r.style.baselineShift >> comma >> r.style.horizontalScale >> comma >> r.style.verticalScale >> comma >> bo >> comma >> it >> comma >> un >> comma >> st >> comma)) return false;
                if(v4 && !(fields >> ko >> comma >> r.style.kern >> comma))return false;
                if(v5 && !(fields >> caps >> comma))return false;
                if(v9 && !(fields >> lig >> comma >> dlig >> comma))return false;
                r.style.kerningOff=ko!=0;
                r.style.caps=(TextCaps)std::clamp(caps,0,2);
                r.style.ligatures=lig!=0;
                r.style.discretionaryLigatures=dlig!=0;
                if (v9) {
                    std::string rest;
                    if (!(fields >> rest)) return false;
                    const size_t sep = rest.find(',');
                    if (sep == std::string::npos) return false;
                    fhex = rest.substr(0, sep);
                    const std::string featDec = unhex(rest.substr(sep + 1));
                    std::istringstream fi(featDec); std::string fitem;
                    while (std::getline(fi, fitem, '|')) {
                        const size_t col = fitem.find(':');
                        if (col == std::string::npos || col == 0) continue;
                        const std::string tag = fitem.substr(0, col);
                        const unsigned long val = strtoul(fitem.substr(col + 1).c_str(), nullptr, 10);
                        r.style.features.push_back({tag, (uint32_t)val});
                    }
                } else {
                    if (!(fields >> fhex)) return false;
                }
                r.style.font = unhex(fhex); r.style.bold=bo!=0; r.style.italic=it!=0; r.style.underline=un!=0; r.style.strikethrough=st!=0; runs.push_back(std::move(r));
            }
            std::istringstream pi(unhex(ph));
            while (std::getline(pi, item, ';')) { if (item.empty()) continue; std::istringstream fields(item); ParagraphRun r; char comma;
                if (!(fields >> r.bytes >> comma >> r.style.align >> comma >> r.style.firstIndent >> comma >> r.style.startIndent >> comma >> r.style.endIndent >> comma >> r.style.spaceBefore >> comma >> r.style.spaceAfter >> comma >> r.style.autoLeading)) return false;
                if (v8) {
                    int dir = 0;
                    if (!(fields >> comma >> dir)) return false;
                    r.style.direction = (TextDirection)std::clamp(dir, 0, 2);
                }
                paragraphs.push_back(r);
            }
        }
        if (v6) {
            std::string wh; int horizontal = 1;
            if (!(in >> wh >> warpBend >> warpHDistort >> warpVDistort >> horizontal)) return false;
            warpStyle = unhex(wh); if (warpStyle.empty()) warpStyle = "warpNone";
            warpHorizontal = horizontal != 0;
            auto finite = [](float& v) { if (!std::isfinite(v)) v = 0; };
            finite(warpBend); finite(warpHDistort); finite(warpVDistort);
        }
        if (v7) {
            int areaOn = 0, areaEO = 0;
            if (!(in >> areaOn >> areaEO)) return false;
            areaText = areaOn != 0;
            areaEvenOdd = areaEO != 0;
        }
        if (v10) {
            int aa = 4;
            if (!(in >> aa)) return false;
            antiAlias = (TextAntiAlias)std::clamp(aa, 0, 4);
        }
    } else {
        char s1[65536], s2[4096];
        const int fields = sscanf(blob.c_str(), "text1 %65535s %4095s %f %f %f %d %d %f %f %f %f %f %f %f", s1, s2, &size, &x, &y, &al, &v, &tracking, &leading, &boxWidth, &boxHeight, &scaleX, &scaleY, &rotation);
        if (fields != 9 && fields != 11 && fields != 14) return false;
        textHex = s1; fontHex = s2;
        if (fields == 9) boxWidth = boxHeight = 0;
        if (fields != 14) scaleX = scaleY = 1, rotation = 0;
        path.clear(); pathText = pathFlip = false; pathStart = 0; pathEnd = -1;
    }
    boxWidth = std::max(0.0f, boxWidth); boxHeight = std::max(0.0f, boxHeight);
    scaleX = std::clamp(scaleX, 0.01f, 100.0f); scaleY = std::clamp(scaleY, 0.01f, 100.0f);
    if (!std::isfinite(rotation)) rotation = 0;
    if (!std::isfinite(pathStart)) pathStart = 0;
    if (!std::isfinite(pathEnd)) pathEnd = -1;
    str = unhex(textHex); font = unhex(fontHex); align = std::clamp(al, 0, 2); vertical = v != 0;
    return true;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::char_runs): runs always cover the text and
// their boundaries are UTF-8 character boundaries; any missing tail inherits the layer style.
std::vector<TextRun> Text::normalizedRuns() const {
    TextStyle base; base.font=font; base.size=size; base.tracking=tracking; base.leading=leading;
    std::vector<TextRun> out;
    auto boundary = [&](size_t n) { n=std::min(n,str.size()); while (n<str.size() && n && (static_cast<unsigned char>(str[n])&0xc0)==0x80) ++n; return n; };
    size_t raw=0, at=0;
    if(str.empty()) return {{0,runs.empty()?base:runs.front().style}};
    for (const TextRun& run : runs) {
        const size_t end=boundary(run.bytes>str.size()-std::min(raw,str.size())?str.size():raw+run.bytes);
        if(end>at) out.push_back({end-at,run.style});
        at=end;
        if(raw<str.size()) raw=std::min(str.size(),raw+std::min(run.bytes,str.size()-raw));
        if(raw>=str.size()) break;
    }
    if(at<str.size()) { const TextStyle tail=out.empty()?(runs.empty()?base:runs.back().style):out.back().style; if(!out.empty()&&out.back().style==tail) out.back().bytes+=str.size()-at; else out.push_back({str.size()-at,tail}); }
    return out;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::char_runs): byte run lengths map to the
// character indices used by the editor and layout, not one entry per UTF-8 byte.
std::vector<TextStyle> Text::characterStyles() const {
    std::vector<TextStyle> out;
    size_t at = 0;
    for (const TextRun& run : normalizedRuns()) {
        const size_t end = std::min(str.size(), at + run.bytes);
        while (at < end) {
            size_t length = 0;
            utf8CodePoint(str, at, length);
            if (!length || at + length > end) break;
            out.push_back(run.style);
            at += length;
        }
    }
    return out;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::paragraph_runs): paragraph runs cover text bytes.
std::vector<ParagraphRun> Text::normalizedParagraphs() const {
    std::vector<ParagraphRun> out; size_t raw=0,at=0;
    if(str.empty()) return {{0,paragraphs.empty()?ParagraphStyle{}:paragraphs.front().style}};
    for(const ParagraphRun& run:paragraphs) { const size_t limit=run.bytes>str.size()-std::min(raw,str.size())?str.size():raw+run.bytes; size_t end=limit; while(end<str.size()&&end&&(static_cast<unsigned char>(str[end])&0xc0)==0x80)++end; if(end>at)out.push_back({end-at,run.style}); at=end; raw=limit; if(raw>=str.size())break; }
    if(at<str.size()) { const ParagraphStyle tail=out.empty()?(paragraphs.empty()?ParagraphStyle{}:paragraphs.back().style):out.back().style; if(!out.empty()&&out.back().style==tail)out.back().bytes+=str.size()-at; else out.push_back({str.size()-at,tail}); }
    // after PhotoCraft (crates/doc/src/lib.rs TextLayer::paragraph_runs): a trailing newline
    // has a final empty paragraph marker whose style may be stored in a zero-byte final run.
    if(!paragraphs.empty() && !str.empty() && (str.back()=='\n'||str.back()=='\r') && paragraphs.back().bytes<=1) {
        size_t preceding=0;
        for(size_t i=0;i+1<paragraphs.size();++i) {
            if(paragraphs[i].bytes>str.size()-std::min(preceding,str.size())) { preceding=str.size()+1; break; }
            preceding+=paragraphs[i].bytes;
        }
        if(preceding==str.size()) out.push_back({0,paragraphs.back().style});
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs replace_text): insertions inherit the
// character before the caret, replacements inherit the first removed character, and paragraph
// insertion at a paragraph start belongs to that following paragraph.
bool Text::replaceText(size_t startByte,size_t endByte,const std::string& inserted){
    startByte=std::min(startByte,str.size());endByte=std::clamp(endByte,startByte,str.size());
    while(startByte<str.size()&&startByte&&(static_cast<unsigned char>(str[startByte])&0xc0)==0x80)++startByte;
    while(endByte<str.size()&&endByte&&(static_cast<unsigned char>(str[endByte])&0xc0)==0x80)++endByte;
    std::string replacement;replacement.reserve(inserted.size());
    for(size_t i=0;i<inserted.size();++i){if(inserted[i]=='\r'){if(i+1<inserted.size()&&inserted[i+1]=='\n')++i;replacement.push_back('\n');}else replacement.push_back(inserted[i]);}
    const TextStyle firstChar=normalizedRuns().front().style;
    const auto oldParas=normalizedParagraphs();const ParagraphStyle firstPara=oldParas.empty()?ParagraphStyle{}:oldParas.front().style;
    const bool hadTrailingEmpty=!oldParas.empty()&&oldParas.back().bytes==0&&(!str.empty()&&(str.back()=='\n'||str.back()=='\r'));
    auto charRuns=normalizedRuns();
    auto paraRuns=oldParas;
    auto adjust=[&](auto runs,size_t a,size_t b,size_t add,bool paragraph,const auto& fallback,auto equal){
        using Run=typename decltype(runs)::value_type;
        std::vector<Run> out;size_t at=0;
        auto push=[&](size_t len,const auto& style){if(!len){if(out.empty()&&add==0)out.push_back({0,style});return;}
            if(!out.empty()&&equal(out.back().style,style))out.back().bytes+=len;else out.push_back({len,style});};
        auto startsHere=[&]()->size_t{size_t s=0;for(size_t i=0;i<runs.size();++i){if(s==a&&runs[i].bytes>0)return i;s+=runs[i].bytes;}return runs.size();};
        size_t host=runs.empty()?0:runs.size()-1;
        if(paragraph&&a==b&&hadTrailingEmpty&&!runs.empty()&&runs.back().bytes==0&&a==str.size())host=runs.size()-1;
        else if(paragraph&&a==b&&a>0){const size_t next=startsHere();if(next<runs.size())host=next;else host=runs.empty()?0:runs.size()-1;}
        else if(!runs.empty()){
            for(size_t i=0;i<runs.size();++i){const size_t rs=at,re=at+runs[i].bytes;at=re;
                if(a==0?(re>0||rs==0):(a<b?(a>=rs&&a<re):(a>rs&&a<=re))){host=i;break;}}
        }
        at=0;
        for(size_t i=0;i<runs.size();++i){const size_t rs=at,re=at+runs[i].bytes;at=re;
            const size_t keep=(std::clamp(a,rs,re)-rs)+(re-std::clamp(b,rs,re));
            const size_t len=keep+(i==host?add:0);push(len,runs[i].style);
        }
        if(out.empty())out.push_back({0,runs.empty()?fallback:runs.front().style});
        return out;
    };
    auto sameChar=[](const TextStyle& a,const TextStyle& b){return a==b;};
    auto samePara=[](const ParagraphStyle& a,const ParagraphStyle& b){return a==b;};
    const size_t add=replacement.size();
    auto nextChars=adjust(charRuns,startByte,endByte,add,false,firstChar,sameChar);
    auto nextParas=adjust(paraRuns,startByte,endByte,add,true,firstPara,samePara);
    str.replace(startByte,endByte-startByte,replacement);
    runs=std::move(nextChars);paragraphs=std::move(nextParas);
    if(runs.empty())runs.push_back({0,firstChar});
    if(paragraphs.empty())paragraphs.push_back({0,firstPara});
    if(str.empty()){runs={{0,runs.front().style}};paragraphs={{0,paragraphs.front().style}};}
    else if((str.back()=='\n'||str.back()=='\r')&&(paragraphs.empty()||paragraphs.back().bytes!=0))paragraphs.push_back({0,paragraphs.empty()?firstPara:paragraphs.back().style});
    syncSummary();return true;
}

// after PhotoCraft (crates/doc/src/lib.rs TextLayer::sync_summary): simple layer fields mirror
// the first resolved character run so existing options controls show the start style.
void Text::syncSummary() {
    const auto normalized=normalizedRuns();
    if(normalized.empty()) return;
    font=normalized.front().style.font;
    size=normalized.front().style.size;
    tracking=normalized.front().style.tracking;
    leading=normalized.front().style.leading;
}

const std::vector<FontFile>& systemFonts() {
    static std::vector<FontFile> list;
    static bool done = false;
    if (done) return list;
    done = true;
    std::vector<fs::path> dirs;
    if (const char* w = std::getenv("WINDIR")) dirs.push_back(fs::path(w) / "Fonts");
    if (const char* l = std::getenv("LOCALAPPDATA")) dirs.push_back(fs::path(l) / "Microsoft" / "Windows" / "Fonts");
    dirs.push_back("/usr/share/fonts"); dirs.push_back("/usr/local/share/fonts");
    std::error_code ec;
    for (const auto& d : dirs) {
        for (auto it = fs::recursive_directory_iterator(d, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::string ext = it->path().extension().u8string(); for (auto& c : ext) c = (char)tolower((unsigned char)c);
            if (ext != ".ttf" && ext != ".otf" && ext != ".ttc") continue;
            // its family and style names from the file ("Segoe UI Bold"), else the file's name
            std::ifstream f(it->path(), std::ios::binary);
            std::vector<unsigned char> data((std::istreambuf_iterator<char>(f)), {});
            std::string name;
            stbtt_fontinfo fi;
            const int off = stbtt_GetFontOffsetForIndex(data.data(), 0);
            if (off >= 0 && stbtt_InitFont(&fi, data.data(), off)) {
                auto get = [&](int id) {
                    int len = 0;
                    const char* n = stbtt_GetFontNameString(&fi, &len, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, id);
                    std::string o;
                    for (int i = 0; n && i + 1 < len; i += 2) { const int c = ((unsigned char)n[i] << 8) | (unsigned char)n[i + 1]; o += c < 128 ? (char)c : '?'; }
                    return o;
                };
                const std::string fam = get(1), sub = get(2);
                name = fam.empty() ? "" : (sub.empty() || sub == "Regular" ? fam : fam + " " + sub);
            }
            if (name.empty()) name = it->path().stem().u8string();
            list.push_back({it->path().u8string(), name});
        }
        ec.clear();
    }
    std::sort(list.begin(), list.end(), [](const FontFile& a, const FontFile& b) { return a.name < b.name; });
    list.erase(std::unique(list.begin(), list.end(), [](const FontFile& a, const FontFile& b) { return a.name == b.name; }), list.end());
    return list;
}
std::string defaultFont() {
    for (const char* f : {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"}) {
        std::error_code ec;
        if (fs::exists(f, ec)) return f;
    }
    const auto& all = systemFonts();
    return all.empty() ? std::string() : all.front().path;
}

// loaded fonts, kept
struct Loaded { std::vector<unsigned char> data; stbtt_fontinfo info; bool ok = false; };
static Loaded* fontFor(const std::string& path) {
    static std::map<std::string, Loaded> cache;
    static std::mutex lock;
    std::lock_guard<std::mutex> g(lock);
    auto it = cache.find(path);
    if (it != cache.end()) return it->second.ok ? &it->second : nullptr;
    Loaded& L = cache[path];
    std::string filePath = path;
    int ttcIndex = 0;
    const size_t hash = path.rfind('#');
    if (hash != std::string::npos && hash + 1 < path.size()) {
        bool allDigits = true;
        for (size_t i = hash + 1; i < path.size(); ++i) if (!isdigit((unsigned char)path[i])) { allDigits = false; break; }
        if (allDigits) {
            std::error_code ec;
            const std::string cand = path.substr(0, hash);
            if (fs::exists(fs::u8path(cand), ec)) {
                filePath = cand;
                ttcIndex = std::atoi(path.c_str() + hash + 1);
            }
        }
    }
    // read whole in one go (a byte-at-a-time stream was slow on big fonts); u8path keeps non-English folders working
    std::ifstream f(fs::u8path(filePath), std::ios::binary | std::ios::ate);
    if (f) {
        const std::streamoff size = f.tellg();
        if (size > 0) { L.data.resize((size_t)size); f.seekg(0); f.read((char*)L.data.data(), size); if (!f) L.data.clear(); }
    }
    const int off = L.data.empty() ? -1 : stbtt_GetFontOffsetForIndex(L.data.data(), ttcIndex);
    L.ok = off >= 0 && stbtt_InitFont(&L.info, L.data.data(), off);
    return L.ok ? &L : nullptr;
}

// after PhotoCraft (crates/text/src/fonts.rs FaceInfo, crates/ui-egui/src/tools/type_tool/fonts.rs style_names):
// scan installed font files and TTC collections, grouping faces by OpenType typographic family (name 16 / 1)
// and sorting styles lightest weight first, upright before italic.
static std::string fontLower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static std::string fontNormPath(std::string p) {
    for (char& c : p) { if (c == '\\') c = '/'; c = (char)tolower((unsigned char)c); }
    return p;
}
const std::vector<FontFamilyInfo>& systemFontFamilies() {
    static std::vector<FontFamilyInfo> families;
    static bool done = false;
    if (done) return families;
    done = true;
    std::vector<fs::path> dirs;
    if (const char* w = std::getenv("WINDIR")) dirs.push_back(fs::path(w) / "Fonts");
    if (const char* l = std::getenv("LOCALAPPDATA")) dirs.push_back(fs::path(l) / "Microsoft" / "Windows" / "Fonts");
    dirs.push_back("/usr/share/fonts"); dirs.push_back("/usr/local/share/fonts");
    std::map<std::string, std::vector<FontFaceInfo>> grouped;
    std::map<std::string, std::string> canonicalName;
    std::error_code ec;
    for (const auto& d : dirs) {
        for (auto it = fs::recursive_directory_iterator(d, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::string ext = fontLower(it->path().extension().u8string());
            if (ext != ".ttf" && ext != ".otf" && ext != ".ttc") continue;
            std::ifstream f(it->path(), std::ios::binary | std::ios::ate);
            if (!f) continue;
            const std::streamoff sz = f.tellg();
            if (sz <= 0 || sz > 64 * 1024 * 1024) continue;
            std::vector<unsigned char> data((size_t)sz);
            f.seekg(0); f.read((char*)data.data(), sz);
            if (!f) continue;
            const int nFaces = std::clamp(stbtt_GetNumberOfFonts(data.data()), 0, 32);
            const std::string basePath = it->path().u8string();
            for (int fiIdx = 0; fiIdx < nFaces; ++fiIdx) {
                const int off = stbtt_GetFontOffsetForIndex(data.data(), fiIdx);
                stbtt_fontinfo fi;
                if (off < 0 || !stbtt_InitFont(&fi, data.data(), off)) continue;
                auto getName = [&](int id) {
                    int len = 0;
                    const char* n = stbtt_GetFontNameString(&fi, &len, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, id);
                    std::string o;
                    for (int i = 0; n && i + 1 < len; i += 2) {
                        const int c = ((unsigned char)n[i] << 8) | (unsigned char)n[i + 1];
                        if (c >= 32 && c < 127) o += (char)c;
                    }
                    return o;
                };
                std::string fam = getName(16);
                if (fam.empty()) fam = getName(1);
                if (fam.empty()) fam = it->path().stem().u8string();
                std::string sty = getName(17);
                if (sty.empty()) sty = getName(2);
                if (sty.empty()) sty = "Regular";
                int weight = 400;
                bool italic = false;
                const stbtt_uint32 os2 = stbtt__find_table(fi.data, fi.fontstart, "OS/2");
                if (os2 && os2 + 64 <= data.size()) {
                    const int w = ttUSHORT(data.data() + os2 + 4);
                    if (w >= 100 && w <= 1000) weight = w;
                    const int sel = ttUSHORT(data.data() + os2 + 62);
                    italic = (sel & 1) != 0 || (sel & 512) != 0;
                }
                const std::string styLow = fontLower(sty);
                if (styLow.find("italic") != std::string::npos || styLow.find("oblique") != std::string::npos) italic = true;
                const std::string key = fontLower(fam);
                if (canonicalName.find(key) == canonicalName.end()) canonicalName[key] = fam;
                const std::string facePath = fiIdx == 0 ? basePath : (basePath + "#" + std::to_string(fiIdx));
                grouped[key].push_back({facePath, canonicalName[key], sty, weight, italic, fiIdx});
            }
        }
        ec.clear();
    }
    for (auto& kv : grouped) {
        auto& faces = kv.second;
        std::sort(faces.begin(), faces.end(), [](const FontFaceInfo& a, const FontFaceInfo& b) {
            if (a.weight != b.weight) return a.weight < b.weight;
            if (a.italic != b.italic) return !a.italic && b.italic;
            return a.style < b.style;
        });
        std::vector<FontFaceInfo> dedup;
        for (auto& face : faces) {
            const bool exists = std::any_of(dedup.begin(), dedup.end(),
                [&](const FontFaceInfo& e) { return fontLower(e.style) == fontLower(face.style); });
            if (!exists) dedup.push_back(std::move(face));
        }
        if (!dedup.empty()) families.push_back({canonicalName[kv.first], std::move(dedup)});
    }
    std::sort(families.begin(), families.end(), [](const FontFamilyInfo& a, const FontFamilyInfo& b) {
        return fontLower(a.family) < fontLower(b.family);
    });
    return families;
}
std::string fontFamilyOf(const std::string& path) {
    const std::string target = fontNormPath(path.empty() ? defaultFont() : path);
    for (const auto& fam : systemFontFamilies()) {
        for (const auto& face : fam.faces) {
            if (fontNormPath(face.path) == target) return fam.family;
        }
    }
    return "Segoe UI";
}
std::string fontStyleOf(const std::string& path) {
    const std::string target = fontNormPath(path.empty() ? defaultFont() : path);
    for (const auto& fam : systemFontFamilies()) {
        for (const auto& face : fam.faces) {
            if (fontNormPath(face.path) == target) return face.style;
        }
    }
    return "Regular";
}
std::vector<std::string> fontStylesForFamily(const std::string& family) {
    const std::string key = fontLower(family);
    for (const auto& fam : systemFontFamilies()) {
        if (fontLower(fam.family) == key) {
            std::vector<std::string> out;
            out.reserve(fam.faces.size());
            for (const auto& face : fam.faces) out.push_back(face.style);
            if (!out.empty()) return out;
        }
    }
    return {"Regular"};
}
std::string fontPathForFamilyStyle(const std::string& family, const std::string& style) {
    const std::string fkey = fontLower(family), skey = fontLower(style);
    for (const auto& fam : systemFontFamilies()) {
        if (fontLower(fam.family) != fkey) continue;
        for (const auto& face : fam.faces) {
            if (fontLower(face.style) == skey) return face.path;
        }
        for (const auto& face : fam.faces) {
            if (fontLower(face.style) == "regular") return face.path;
        }
        if (!fam.faces.empty()) return fam.faces.front().path;
    }
    return defaultFont();
}

// after PhotoCraft (crates/text/src/fonts.rs feature_records, crates/text/src/layout/style.rs):
// OpenType GSUB FeatureList inspection and LookupType 1 (Single) + LookupType 4 (Ligature) shaping.
static uint16_t otBe16(const unsigned char* p, size_t len, size_t off) {
    return off + 2 <= len ? (uint16_t)((p[off] << 8) | p[off + 1]) : 0;
}
static uint32_t otBe32(const unsigned char* p, size_t len, size_t off) {
    return off + 4 <= len ? (((uint32_t)p[off] << 24) | ((uint32_t)p[off + 1] << 16) | ((uint32_t)p[off + 2] << 8) | p[off + 3]) : 0;
}
static int gsubCoverageIndex(const unsigned char* d, size_t len, size_t covOff, uint16_t glyph) {
    if (covOff + 4 > len) return -1;
    const uint16_t fmt = otBe16(d, len, covOff);
    const uint16_t cnt = otBe16(d, len, covOff + 2);
    if (fmt == 1) {
        if (covOff + 4 + (size_t)cnt * 2 > len) return -1;
        int lo = 0, hi = (int)cnt - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            const uint16_t g = otBe16(d, len, covOff + 4 + (size_t)mid * 2);
            if (g == glyph) return mid;
            if (g < glyph) lo = mid + 1; else hi = mid - 1;
        }
    } else if (fmt == 2) {
        if (covOff + 4 + (size_t)cnt * 6 > len) return -1;
        int lo = 0, hi = (int)cnt - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            const size_t ro = covOff + 4 + (size_t)mid * 6;
            const uint16_t g0 = otBe16(d, len, ro), g1 = otBe16(d, len, ro + 2), startIdx = otBe16(d, len, ro + 4);
            if (glyph >= g0 && glyph <= g1) return (int)startIdx + (int)(glyph - g0);
            if (glyph < g0) hi = mid - 1; else lo = mid + 1;
        }
    }
    return -1;
}
static void gsubCollectLookups(const Loaded& loaded, const std::vector<std::string>& tags, std::vector<uint16_t>& outLookups) {
    outLookups.clear();
    if (tags.empty()) return;
    const unsigned char* d = loaded.data.data();
    const size_t len = loaded.data.size();
    const stbtt_uint32 gsub = stbtt__find_table(loaded.info.data, loaded.info.fontstart, "GSUB");
    if (!gsub || (size_t)gsub + 10 > len) return;
    const size_t featList = (size_t)gsub + otBe16(d, len, (size_t)gsub + 6);
    if (featList + 2 > len) return;
    const uint16_t featCount = otBe16(d, len, featList);
    if (featList + 2 + (size_t)featCount * 6 > len) return;
    for (uint16_t i = 0; i < featCount; ++i) {
        const size_t rec = featList + 2 + (size_t)i * 6;
        const std::string tag((const char*)(d + rec), 4);
        if (std::find(tags.begin(), tags.end(), tag) == tags.end()) continue;
        const size_t fOff = featList + otBe16(d, len, rec + 4);
        if (fOff + 4 > len) continue;
        const uint16_t lCnt = otBe16(d, len, fOff + 2);
        if (fOff + 4 + (size_t)lCnt * 2 > len) continue;
        for (uint16_t k = 0; k < lCnt; ++k) outLookups.push_back(otBe16(d, len, fOff + 4 + (size_t)k * 2));
    }
    std::sort(outLookups.begin(), outLookups.end());
    outLookups.erase(std::unique(outLookups.begin(), outLookups.end()), outLookups.end());
}
bool fontHasOpenTypeFeature(const std::string& path, const std::string& tag) {
    if (tag.size() != 4) return false;
    Loaded* loaded = fontFor(path.empty() ? defaultFont() : path);
    if (!loaded) return false;
    std::vector<uint16_t> lookups;
    gsubCollectLookups(*loaded, {tag}, lookups);
    return !lookups.empty();
}
static bool gsubApplySingleSubtable(const unsigned char* d, size_t len, size_t subOff, uint16_t& glyph) {
    if (subOff + 6 > len) return false;
    const uint16_t fmt = otBe16(d, len, subOff);
    const size_t cov = subOff + otBe16(d, len, subOff + 2);
    const int ci = gsubCoverageIndex(d, len, cov, glyph);
    if (ci < 0) return false;
    if (fmt == 1) {
        const int16_t delta = (int16_t)otBe16(d, len, subOff + 4);
        glyph = (uint16_t)((int)glyph + (int)delta);
        return true;
    }
    if (fmt == 2) {
        const uint16_t cnt = otBe16(d, len, subOff + 4);
        if (ci < (int)cnt && subOff + 6 + (size_t)ci * 2 + 2 <= len) {
            glyph = otBe16(d, len, subOff + 6 + (size_t)ci * 2);
            return true;
        }
    }
    return false;
}
static bool gsubApplyLigatureSubtable(const unsigned char* d, size_t len, size_t subOff,
                                      const std::vector<uint16_t>& glyphs, size_t pos,
                                      uint16_t& outLig, size_t& outConsumed) {
    if (subOff + 6 > len || otBe16(d, len, subOff) != 1) return false;
    const size_t cov = subOff + otBe16(d, len, subOff + 2);
    const int ci = gsubCoverageIndex(d, len, cov, glyphs[pos]);
    if (ci < 0) return false;
    const uint16_t setCnt = otBe16(d, len, subOff + 4);
    if (ci >= (int)setCnt || subOff + 6 + (size_t)ci * 2 + 2 > len) return false;
    const size_t setOff = subOff + otBe16(d, len, subOff + 6 + (size_t)ci * 2);
    if (setOff + 2 > len) return false;
    const uint16_t ligCnt = otBe16(d, len, setOff);
    for (uint16_t li = 0; li < ligCnt; ++li) {
        if (setOff + 2 + (size_t)li * 2 + 2 > len) break;
        const size_t ligOff = setOff + otBe16(d, len, setOff + 2 + (size_t)li * 2);
        if (ligOff + 4 > len) continue;
        const uint16_t ligGlyph = otBe16(d, len, ligOff);
        const uint16_t compCnt = otBe16(d, len, ligOff + 2);
        if (compCnt < 2 || pos + compCnt > glyphs.size()) continue;
        if (ligOff + 4 + (size_t)(compCnt - 1) * 2 > len) continue;
        bool match = true;
        for (uint16_t c = 1; c < compCnt; ++c) {
            if (glyphs[pos + c] != otBe16(d, len, ligOff + 4 + (size_t)(c - 1) * 2)) { match = false; break; }
        }
        if (match) { outLig = ligGlyph; outConsumed = compCnt; return true; }
    }
    return false;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs feature_on, set_feature, numerals_style_of, apply_numerals)
bool textFeatureOn(const TextStyle& st, const std::string& tag) {
    if (tag == "liga") return st.ligatures;
    if (tag == "dlig") return st.discretionaryLigatures;
    for (const auto& f : st.features) if (f.tag == tag && f.value > 0) return true;
    return false;
}
void textSetFeature(TextStyle& st, const std::string& tag, bool on) {
    if (tag == "liga") { st.ligatures = on; return; }
    if (tag == "dlig") { st.discretionaryLigatures = on; return; }
    st.features.erase(std::remove_if(st.features.begin(), st.features.end(), [&](const FontFeature& f) { return f.tag == tag; }), st.features.end());
    if (on) st.features.push_back({tag, 1});
}
bool textFeatureOnAt(const Text& t, size_t ci, const std::string& tag) {
    const auto styles = t.characterStyles();
    if (styles.empty()) {
        const auto runs = t.normalizedRuns();
        return !runs.empty() && textFeatureOn(runs.front().style, tag);
    }
    return textFeatureOn(styles[std::min(ci, styles.size() - 1)], tag);
}
static std::vector<const char*> numeralTagsFor(NumeralsStyle style) {
    switch (style) {
        case NumeralsStyle::Default: return {};
        case NumeralsStyle::Lining: return {"lnum"};
        case NumeralsStyle::Oldstyle: return {"onum"};
        case NumeralsStyle::Proportional: return {"pnum"};
        case NumeralsStyle::Tabular: return {"tnum"};
        case NumeralsStyle::ProportionalLining: return {"pnum", "lnum"};
        case NumeralsStyle::TabularLining: return {"tnum", "lnum"};
        case NumeralsStyle::ProportionalOldstyle: return {"pnum", "onum"};
        case NumeralsStyle::TabularOldstyle: return {"tnum", "onum"};
    }
    return {};
}
std::optional<NumeralsStyle> textNumeralsStyleOf(const TextStyle& st) {
    static const char* kAllNumTags[4] = {"lnum", "onum", "pnum", "tnum"};
    for (int i = 0; i <= (int)NumeralsStyle::TabularOldstyle; ++i) {
        const auto candidate = (NumeralsStyle)i;
        const auto want = numeralTagsFor(candidate);
        bool ok = true;
        for (const char* tag : kAllNumTags) {
            const bool expect = std::any_of(want.begin(), want.end(), [&](const char* w) { return std::strcmp(w, tag) == 0; });
            if (textFeatureOn(st, tag) != expect) { ok = false; break; }
        }
        if (ok) return candidate;
    }
    return std::nullopt;
}
std::optional<NumeralsStyle> textNumeralsStyleAt(const Text& t, size_t ci) {
    const auto styles = t.characterStyles();
    if (styles.empty()) {
        const auto runs = t.normalizedRuns();
        return runs.empty() ? std::nullopt : textNumeralsStyleOf(runs.front().style);
    }
    return textNumeralsStyleOf(styles[std::min(ci, styles.size() - 1)]);
}
void textApplyNumerals(TextStyle& st, NumeralsStyle style) {
    static const char* kAllNumTags[4] = {"lnum", "onum", "pnum", "tnum"};
    const auto want = numeralTagsFor(style);
    for (const char* tag : kAllNumTags) {
        const bool on = std::any_of(want.begin(), want.end(), [&](const char* w) { return std::strcmp(w, tag) == 0; });
        textSetFeature(st, tag, on);
    }
}
template <class Fn>
static bool textMutateStyleRange(Text& t, size_t start, size_t end, const Fn& fn) {
    auto styles = t.characterStyles();
    if (styles.empty()) {
        auto runs = t.normalizedRuns();
        if (runs.empty()) return false;
        TextStyle before = runs.front().style;
        fn(runs.front().style);
        if (runs.front().style == before) return false;
        t.runs = std::move(runs);
        t.syncSummary();
        return true;
    }
    if (start > end) std::swap(start, end);
    start = std::min(start, styles.size());
    end = std::min(end, styles.size());
    if (start == end) { start = 0; end = styles.size(); }
    bool changed = false;
    for (size_t i = start; i < end; ++i) {
        TextStyle before = styles[i];
        fn(styles[i]);
        if (!(styles[i] == before)) changed = true;
    }
    if (!changed) return false;
    std::vector<size_t> offsets;
    size_t byte = 0;
    while (byte < t.str.size()) {
        offsets.push_back(byte);
        size_t len = 0;
        utf8CodePoint(t.str, byte, len);
        byte += std::max<size_t>(1, len);
    }
    t.runs.clear();
    for (size_t i = 0; i < styles.size() && i < offsets.size(); ++i) {
        const size_t len = (i + 1 < offsets.size() ? offsets[i + 1] : t.str.size()) - offsets[i];
        if (!t.runs.empty() && t.runs.back().style == styles[i]) t.runs.back().bytes += len;
        else t.runs.push_back({len, styles[i]});
    }
    t.syncSummary();
    return true;
}
bool textSetOpenTypeFeature(Text& t, size_t start, size_t end, const std::string& tag, bool on) {
    return textMutateStyleRange(t, start, end, [&](TextStyle& st) { textSetFeature(st, tag, on); });
}
bool textSetOpenTypeNumerals(Text& t, size_t start, size_t end, NumeralsStyle style) {
    return textMutateStyleRange(t, start, end, [&](TextStyle& st) { textApplyNumerals(st, style); });
}
// The OS/2 table stores strikeout size and position in font units. stb exposes the matching
// underline metrics from the post table, so both decorations use the font's own measurements.
static std::pair<int,int> strikeMetrics(Loaded& loaded) {
    const stbtt_uint32 table=stbtt__find_table(loaded.info.data,loaded.info.fontstart,"OS/2");
    if(!table||table+30>loaded.data.size())return {0,0};
    return {ttSHORT(loaded.data.data()+table+28),ttUSHORT(loaded.data.data()+table+26)};
}

// Keep the source character index with each glyph; wrapped lines must still resolve the
// character style that was attached before layout. `glyphId >= 0` holds an OpenType GSUB-shaped glyph.
struct TextGlyph { int codepoint = 0; size_t character = 0; float sizeScale = 1.0f; size_t byteStart = 0, byteEnd = 0; int glyphId = -1; };
static const TextStyle& styleForCharacter(const std::vector<TextStyle>& styles, size_t character, const TextStyle& fallback) {
    return character < styles.size() ? styles[character] : fallback;
}
static Loaded* fontForStyle(const TextStyle& style, const std::string& fallback) {
    const std::string& font = style.font.empty() ? fallback : style.font;
    return fontFor(font.empty() ? defaultFont() : font);
}
// after PhotoCraft (crates/text/src/layout/shaping.rs fallback_stack): when the chosen face
// lacks a glyph (Japanese, Chinese, Korean, symbols), fall back to an installed system face.
static Loaded* fontForCodepoint(Loaded* primary, int cp) {
    if (!primary || cp <= 0x20 || stbtt_FindGlyphIndex(&primary->info, cp) != 0) return primary;
    static const std::vector<Loaded*>& fallbacks = []() -> const std::vector<Loaded*>& {
        static std::vector<Loaded*> list;
        static const char* paths[] = {
            "C:/Windows/Fonts/YuGothR.ttc",
            "C:/Windows/Fonts/msyh.ttc",
            "C:/Windows/Fonts/malgun.ttf",
            "C:/Windows/Fonts/msgothic.ttc",
            "C:/Windows/Fonts/seguisym.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        };
        std::error_code ec;
        for (const char* p : paths) {
            if (fs::exists(p, ec)) {
                if (Loaded* l = fontFor(p)) list.push_back(l);
            }
        }
        return list;
    }();
    for (Loaded* fb : fallbacks) {
        if (fb && stbtt_FindGlyphIndex(&fb->info, cp) != 0) return fb;
    }
    return primary;
}
static float glyphAdvance(const TextGlyph& glyph, const TextGlyph* next, const std::vector<TextStyle>& styles,
                          const TextStyle& fallback, const std::string& fallbackFont) {
    const TextStyle& style = styleForCharacter(styles, glyph.character, fallback);
    Loaded* loaded = fontForCodepoint(fontForStyle(style, fallbackFont), glyph.codepoint);
    if (!loaded) return 0;
    const float size = std::max(1.0f, style.size*glyph.sizeScale);
    const float scale = stbtt_ScaleForPixelHeight(&loaded->info, size);
    const int gid = glyph.glyphId >= 0 ? glyph.glyphId : stbtt_FindGlyphIndex(&loaded->info, glyph.codepoint);
    int advance = 0, bearing = 0;
    stbtt_GetGlyphHMetrics(&loaded->info, gid, &advance, &bearing);
    float kern = next && next->codepoint!='\t' && glyph.codepoint!='\t' ? style.kern / 1000.0f * size : 0.0f;
    if (next && next->codepoint!='\t' && glyph.codepoint!='\t' && !style.kerningOff) {
        const TextStyle& nextStyle = styleForCharacter(styles, next->character, fallback);
        const std::string& font = style.font.empty() ? fallbackFont : style.font;
        const std::string& nextFont = nextStyle.font.empty() ? fallbackFont : nextStyle.font;
        if (font == nextFont && style.size == nextStyle.size) {
            const int nextGid = next->glyphId >= 0 ? next->glyphId : stbtt_FindGlyphIndex(&loaded->info, next->codepoint);
            kern += stbtt_GetGlyphKernAdvance(&loaded->info, gid, nextGid) * scale;
        }
    }
    const float horizontalScale=std::isfinite(style.horizontalScale)&&style.horizontalScale>0?style.horizontalScale:1.0f;
    return (advance * scale + kern + style.tracking / 1000.0f * size) * horizontalScale;
}

// after PhotoCraft (crates/text/src/layout/style.rs): apply active OpenType GSUB Single (Type 1)
// and Ligature (Type 4) lookups per same-font/same-style run on a paragraph's glyphs.
static void gsubShapeGlyphs(std::vector<TextGlyph>& line, const std::vector<TextStyle>& styles,
                            const TextStyle& fallback, const std::string& fallbackFont) {
    if (line.empty()) return;
    std::vector<TextGlyph> out;
    out.reserve(line.size());
    size_t i = 0;
    while (i < line.size()) {
        const TextStyle& st = styleForCharacter(styles, line[i].character, fallback);
        Loaded* loaded = fontForCodepoint(fontForStyle(st, fallbackFont), line[i].codepoint);
        size_t j = i + 1;
        while (j < line.size()) {
            const TextStyle& st2 = styleForCharacter(styles, line[j].character, fallback);
            if (!(st2 == st) || line[j].sizeScale != line[i].sizeScale) break;
            if (fontForCodepoint(fontForStyle(st2, fallbackFont), line[j].codepoint) != loaded) break;
            ++j;
        }
        std::vector<std::string> tags;
        if (st.ligatures) { tags.push_back("liga"); tags.push_back("clig"); }
        if (st.discretionaryLigatures) tags.push_back("dlig");
        for (const auto& f : st.features) if (f.value > 0 && f.tag.size() == 4) tags.push_back(f.tag);
        std::vector<uint16_t> lookups;
        if (loaded && !tags.empty()) gsubCollectLookups(*loaded, tags, lookups);
        if (!loaded || lookups.empty()) {
            for (size_t k = i; k < j; ++k) out.push_back(line[k]);
            i = j;
            continue;
        }
        const unsigned char* d = loaded->data.data();
        const size_t len = loaded->data.size();
        const stbtt_uint32 gsub = stbtt__find_table(loaded->info.data, loaded->info.fontstart, "GSUB");
        const size_t lookupList = gsub && (size_t)gsub + 10 <= len ? (size_t)gsub + otBe16(d, len, (size_t)gsub + 8) : 0;
        const uint16_t lookupCount = lookupList && lookupList + 2 <= len ? otBe16(d, len, lookupList) : 0;
        std::vector<TextGlyph> run(line.begin() + (std::ptrdiff_t)i, line.begin() + (std::ptrdiff_t)j);
        std::vector<uint16_t> gids(run.size());
        for (size_t k = 0; k < run.size(); ++k) {
            const int g = run[k].glyphId >= 0 ? run[k].glyphId : stbtt_FindGlyphIndex(&loaded->info, run[k].codepoint);
            gids[k] = (uint16_t)std::clamp(g, 0, 65535);
            run[k].glyphId = gids[k];
        }
        for (uint16_t li : lookups) {
            if (li >= lookupCount || lookupList + 2 + (size_t)li * 2 + 2 > len) continue;
            const size_t lOff = lookupList + otBe16(d, len, lookupList + 2 + (size_t)li * 2);
            if (lOff + 6 > len) continue;
            const uint16_t lType = otBe16(d, len, lOff);
            const uint16_t subCnt = otBe16(d, len, lOff + 4);
            if (lOff + 6 + (size_t)subCnt * 2 > len) continue;
            auto resolveSub = [&](uint16_t s, uint16_t& effType, size_t& effOff) -> bool {
                const size_t so = lOff + otBe16(d, len, lOff + 6 + (size_t)s * 2);
                if (lType == 7) {
                    if (so + 8 > len || otBe16(d, len, so) != 1) return false;
                    effType = otBe16(d, len, so + 2);
                    effOff = so + otBe32(d, len, so + 4);
                } else {
                    effType = lType;
                    effOff = so;
                }
                return effOff < len;
            };
            // Check effective type of first subtable
            uint16_t firstType = 0; size_t firstOff = 0;
            if (!subCnt || !resolveSub(0, firstType, firstOff)) continue;
            if (firstType == 1) {
                for (size_t k = 0; k < run.size(); ++k) {
                    for (uint16_t s = 0; s < subCnt; ++s) {
                        uint16_t et = 0; size_t eo = 0;
                        if (resolveSub(s, et, eo) && et == 1 && gsubApplySingleSubtable(d, len, eo, gids[k])) {
                            run[k].glyphId = gids[k];
                            break;
                        }
                    }
                }
            } else if (firstType == 4 && run.size() >= 2) {
                std::vector<TextGlyph> nextRun;
                std::vector<uint16_t> nextGids;
                nextRun.reserve(run.size()); nextGids.reserve(gids.size());
                for (size_t k = 0; k < run.size(); ) {
                    uint16_t lig = 0; size_t consumed = 0;
                    bool applied = false;
                    for (uint16_t s = 0; s < subCnt; ++s) {
                        uint16_t et = 0; size_t eo = 0;
                        if (resolveSub(s, et, eo) && et == 4 && gsubApplyLigatureSubtable(d, len, eo, gids, k, lig, consumed)) {
                            applied = true;
                            break;
                        }
                    }
                    if (applied && consumed >= 2 && k + consumed <= run.size()) {
                        TextGlyph merged = run[k];
                        merged.byteEnd = run[k + consumed - 1].byteEnd;
                        merged.glyphId = lig;
                        nextRun.push_back(merged);
                        nextGids.push_back(lig);
                        k += consumed;
                    } else {
                        nextRun.push_back(run[k]);
                        nextGids.push_back(gids[k]);
                        ++k;
                    }
                }
                run.swap(nextRun);
                gids.swap(nextGids);
            }
        }
        for (auto& g : run) out.push_back(g);
        i = j;
    }
    line.swap(out);
}
// after PhotoCraft (crates/text/src/layout/paragraphs.rs next_tab_stop): tabs advance to
// Photoshop's 36 point stops measured from the paragraph edge or point-text anchor.
static float nextTextTabStop(float position,float interval){
    if(!(interval>0)||!std::isfinite(position))return position;
    return (std::floor((position+1e-3f)/interval)+1.0f)*interval;
}
static std::vector<float> glyphAdvances(const std::vector<TextGlyph>& line,const std::vector<TextStyle>& styles,
                                       const TextStyle& fallback,const std::string& fallbackFont,
                                       float tabInterval,float start=0){
    std::vector<float> out(line.size());float position=start;
    for(size_t i=0;i<line.size();++i){
        if(line[i].codepoint=='\t')out[i]=std::max(0.0f,nextTextTabStop(position,tabInterval)-position);
        else out[i]=glyphAdvance(line[i],i+1<line.size()?&line[i+1]:nullptr,styles,fallback,fallbackFont);
        position+=out[i];
    }
    return out;
}
static std::vector<std::vector<TextGlyph>> linesOf(const std::string& s,const std::vector<TextStyle>& styles) {   // UTF-8 to styled glyphs, by line
    std::vector<std::vector<TextGlyph>> lines(1);
    size_t character = 0;
    for (size_t i = 0; i < s.size();) {
        const size_t charStart = i;
        const unsigned char c = s[i];
        int cp = c, n = 1;
        if (c >= 0xF0) { cp = c & 7; n = 4; } else if (c >= 0xE0) { cp = c & 15; n = 3; } else if (c >= 0xC0) { cp = c & 31; n = 2; }
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (s[i + k] & 63);
        i = std::min(s.size(), i + n);
        const size_t charEnd = i;
        if (cp == '\n') lines.emplace_back();
        else if (cp != '\r') {
            static const TextStyle defaultStyle{};
            const TextStyle& style=styleForCharacter(styles,character,defaultStyle);
            if(style.caps==TextCaps::All||style.caps==TextCaps::Small){
                const auto upper=uppercaseCodePoints((uint32_t)cp);size_t mappedBytes=0;for(uint32_t value:upper)mappedBytes+=utf8Length(value);
                const bool isSmallCaps=style.caps==TextCaps::Small&&unicodeLowercase((uint32_t)cp);
                if(mappedBytes==(size_t)n){for(uint32_t value:upper)lines.back().push_back({(int)value,character,isSmallCaps?.7f:1.0f,charStart,charEnd});}
                else lines.back().push_back({cp,character,1.0f,charStart,charEnd});
            }else lines.back().push_back({cp,character,1.0f,charStart,charEnd});
        }
        ++character;
    }
    return lines;
}

// after PhotoCraft (crates/text paragraph layout): wrap at whitespace without splitting a word.
static void wrapLines(std::vector<std::vector<TextGlyph>>& lines, const std::vector<TextStyle>& styles,
                      const TextStyle& fallback, const std::string& fallbackFont, float width,float tabInterval,
                      const std::vector<ParagraphStyle>& paragraphs, float pointsToPixels) {
    if (width <= 0) return;
    std::vector<std::vector<TextGlyph>> wrapped;
    for (const auto& source : lines) {
        const ParagraphStyle* paragraph = !source.empty() && source.front().character < paragraphs.size()
            ? &paragraphs[source.front().character] : nullptr;
        const float startIndent = paragraph ? paragraph->startIndent * pointsToPixels : 0.0f;
        const float endIndent = paragraph ? paragraph->endIndent * pointsToPixels : 0.0f;
        const float firstIndent = paragraph ? paragraph->firstIndent * pointsToPixels : 0.0f;
        std::vector<TextGlyph> line;
        size_t at = 0;
        bool firstLine = true;
        while (at < source.size()) {
            const size_t separator = at;
            while (at < source.size() && (source[at].codepoint == ' ' || source[at].codepoint == '\t')) ++at;
            if (at == source.size()) break;
            size_t end = at;
            while (end < source.size() && source[end].codepoint != ' ' && source[end].codepoint != '\t') ++end;
            std::vector<TextGlyph> word(source.begin() + at, source.begin() + end);
            const auto lineAdv=glyphAdvances(line,styles,fallback,fallbackFont,tabInterval);
            const float used=std::accumulate(lineAdv.begin(),lineAdv.end(),0.0f);
            std::vector<TextGlyph> separators(source.begin()+separator,source.begin()+at);
            auto sepAdv=glyphAdvances(separators,styles,fallback,fallbackFont,tabInterval,used);
            const float sepWidth=std::accumulate(sepAdv.begin(),sepAdv.end(),0.0f);
            const auto wordAdv=glyphAdvances(word,styles,fallback,fallbackFont,tabInterval,used+sepWidth);
            const float wordWidth=std::accumulate(wordAdv.begin(),wordAdv.end(),0.0f);
            const float available = std::max(0.0f, width - startIndent - endIndent - (firstLine ? firstIndent : 0.0f));
            if (!line.empty() && used + sepWidth + wordWidth > available) { wrapped.push_back(std::move(line)); line.clear(); firstLine = false; }
            else line.insert(line.end(),separators.begin(),separators.end());
            line.insert(line.end(), word.begin(), word.end());
            at = end;
        }
        wrapped.push_back(std::move(line));
    }
    lines = std::move(wrapped);
}

// after PhotoCraft (crates/text/src/warp.rs PathFrame): arc-length samples keep glyphs upright
// to the path tangent and make closed paths wrap their distance at the seam.
struct TextPathMetric {
    std::vector<float> points, cumulative;
    bool closed = false;
    float length = 0;
    bool sample(float at, float& x, float& y, float& tx, float& ty) const {
        if (points.size() < 4 || length <= 0) return false;
        if (closed) { at = std::fmod(at, length); if (at < 0) at += length; }
        else if (at < 0 || at > length) return false;
        const size_t n = points.size() / 2;
        size_t seg = 0;
        if (!closed && at >= length) seg = n - 2;
        else while (seg + 1 < cumulative.size() && cumulative[seg + 1] < at) ++seg;
        const size_t next = closed ? (seg + 1) % n : seg + 1;
        const float a = cumulative[seg], b = seg + 1 < cumulative.size() ? cumulative[seg + 1] : length;
        const float dx = points[next * 2] - points[seg * 2], dy = points[next * 2 + 1] - points[seg * 2 + 1];
        const float len = std::hypot(dx, dy); if (len <= 1e-6f) return false;
        const float f = std::clamp((at - a) / std::max(1e-6f, b - a), 0.0f, 1.0f);
        x = points[seg * 2] + dx * f; y = points[seg * 2 + 1] + dy * f; tx = dx / len; ty = dy / len;
        return true;
    }
};

static TextPathMetric pathMetric(const Text& t) {
    TextPathMetric metric;
    const auto flattened = flattenPath(t.path);
    size_t source = 0;
    while (source < t.path.size() && t.path[source].knots.empty()) ++source;
    if (source >= t.path.size() || flattened.empty()) return metric;
    metric.points = flattened.front(); metric.closed = t.path[source].closed;
    if (metric.points.size() < 4) return metric;
    if (t.pathFlip) {
        std::vector<float> reverse;
        for (size_t i = metric.points.size(); i >= 2; i -= 2) { reverse.push_back(metric.points[i - 2]); reverse.push_back(metric.points[i - 1]); }
        metric.points = std::move(reverse);
    }
    const size_t n = metric.points.size() / 2;
    metric.cumulative.resize(n);
    for (size_t i = 1; i < n; ++i) {
        metric.length += std::hypot(metric.points[i * 2] - metric.points[(i - 1) * 2], metric.points[i * 2 + 1] - metric.points[(i - 1) * 2 + 1]);
        metric.cumulative[i] = metric.length;
    }
    if (metric.closed) metric.length += std::hypot(metric.points[0] - metric.points[(n - 1) * 2], metric.points[1] - metric.points[(n - 1) * 2 + 1]);
    return metric;
}

float textAdvance(const Text& t) {
    const auto styles = t.characterStyles();
    TextStyle fallback; fallback.font=t.font; fallback.size=t.size; fallback.tracking=t.tracking; fallback.leading=t.leading;
    const auto lines = linesOf(t.str,styles);
    if (lines.empty() || t.vertical) return 0;
    const auto& line = lines.front(); float width = 0;
    for(float advance:glyphAdvances(line,styles,fallback,t.font,36.0f))width+=advance;
    return std::max(0.0f, width);
}

// ---------- Area Type: after PhotoCraft (crates/text/src/area.rs) ----------

static constexpr size_t AREA_CURVE_PIECES = 16;
static constexpr double AREA_MAX_COORD = 1e7;
static constexpr size_t AREA_MAX_ROW_STEPS = 1024;

// after PhotoCraft (crates/text/src/area.rs cubic)
static void areaCubic(double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3, double t, double& ox, double& oy) {
    const double u = 1.0 - t;
    const double a = u * u * u, b = 3.0 * u * u * t, c = 3.0 * u * t * t, d = t * t * t;
    ox = a * x0 + b * x1 + c * x2 + d * x3;
    oy = a * y0 + b * y1 + c * y2 + d * y3;
}

// after PhotoCraft (crates/text/src/area.rs same)
static bool areaSame(double x0, double y0, double x1, double y1) {
    return std::fabs(x0 - x1) < 1e-9 && std::fabs(y0 - y1) < 1e-9;
}

// after PhotoCraft (crates/text/src/area.rs small): f64 -> f32, rejecting non-finite or > 1e7.
static bool areaFitCoord(double v, float& out) {
    if (!std::isfinite(v) || std::fabs(v) > AREA_MAX_COORD) return false;
    const float f = (float)v;
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

// after PhotoCraft (crates/text/src/area.rs boolean): linear merge of two sorted, disjoint interval lists.
template <typename Fn>
static std::vector<std::pair<float, float>> areaBoolean(const std::vector<std::pair<float, float>>& a,
                                                        const std::vector<std::pair<float, float>>& b, Fn f) {
    std::vector<float> ea, eb;
    ea.reserve(a.size() * 2); eb.reserve(b.size() * 2);
    for (const auto& s : a) { ea.push_back(s.first); ea.push_back(s.second); }
    for (const auto& s : b) { eb.push_back(s.first); eb.push_back(s.second); }
    std::vector<float> xs;
    xs.reserve(ea.size() + eb.size());
    size_t i = 0, j = 0;
    while (i < ea.size() || j < eb.size()) {
        float next = 0;
        if (i < ea.size() && j < eb.size()) {
            if (eb[j] < ea[i]) next = eb[j++];
            else next = ea[i++];
        } else if (i < ea.size()) {
            next = ea[i++];
        } else {
            next = eb[j++];
        }
        if (xs.empty() || xs.back() != next) xs.push_back(next);
    }
    size_t ia = 0, ib = 0;
    std::vector<std::pair<float, float>> out;
    for (size_t k = 0; k + 1 < xs.size(); ++k) {
        const float l = xs[k], r = xs[k + 1];
        const float mid = (l + r) * 0.5f;
        while (ia < a.size() && a[ia].second <= mid) ++ia;
        while (ib < b.size() && b[ib].second <= mid) ++ib;
        const bool inA = ia < a.size() && a[ia].first <= mid;
        const bool inB = ib < b.size() && b[ib].first <= mid;
        if (f(inA, inB)) {
            if (!out.empty() && out.back().second == l) out.back().second = r;
            else out.push_back({l, r});
        }
    }
    return out;
}

// after PhotoCraft (crates/text/src/area.rs union_all)
std::vector<std::pair<float, float>> AreaShape::unionAll(std::vector<std::pair<float, float>> base,
                                                         std::vector<std::pair<float, float>>& more) {
    if (more.empty()) return base;
    std::vector<std::pair<float, float>> all;
    all.reserve(base.size() + more.size());
    for (const auto& s : base) if (s.first < s.second) all.push_back(s);
    for (const auto& s : more) if (s.first < s.second) all.push_back(s);
    more.clear();
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::pair<float, float>> out;
    out.reserve(all.size());
    for (const auto& s : all) {
        if (!out.empty() && s.first <= out.back().second) out.back().second = std::max(out.back().second, s.second);
        else out.push_back(s);
    }
    return out;
}

// after PhotoCraft (crates/text/src/area.rs path_bounds)
bool AreaShape::pathBounds(const BezierPath& path, float out[4]) {
    auto ok = [](float v) { return std::isfinite(v) && std::fabs((double)v) <= AREA_MAX_COORD; };
    bool any = false;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    auto push = [&](float px, float py) -> bool {
        if (!ok(px) || !ok(py)) return false;
        if (!any) { x0 = x1 = px; y0 = y1 = py; any = true; }
        else { x0 = std::min(x0, (double)px); y0 = std::min(y0, (double)py); x1 = std::max(x1, (double)px); y1 = std::max(y1, (double)py); }
        return true;
    };
    for (const auto& sp : path)
        for (const auto& k : sp.knots)
            if (!push(k.ax, k.ay) || !push(k.ix, k.iy) || !push(k.ox, k.oy)) return false;
    if (!any) return false;
    out[0] = (float)x0; out[1] = (float)y0; out[2] = (float)x1; out[3] = (float)y1;
    return true;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::new, crates/doc/src/vector.rs Path::components & effective_op)
std::optional<AreaShape> AreaShape::create(const BezierPath& path, bool vertical, bool evenOdd, bool inverted) {
    if (inverted) return std::nullopt;
    auto map = [&](double x, double y, float& ox, float& oy) -> bool {
        if (vertical) return areaFitCoord(y, ox) && areaFitCoord(-x, oy);
        return areaFitCoord(x, ox) && areaFitCoord(y, oy);
    };
    // Shape components: ranges of subpaths filled together (PATH_JOIN joins the previous component).
    std::vector<std::pair<size_t, size_t>> ranges;
    for (size_t i = 0; i < path.size(); ++i) {
        if (!ranges.empty() && path[i].op == PATH_JOIN) ranges.back().second = i + 1;
        else ranges.push_back({i, i + 1});
    }
    AreaShape shape;
    shape.evenOdd = evenOdd;
    for (const auto& range : ranges) {
        const int op = range.first == 0 ? (int)PATH_COMBINE : path[range.first].op;
        const size_t start = shape.edges.size();
        for (size_t si = range.first; si < range.second; ++si) {
            const Subpath& sub = path[si];
            if (!sub.closed || sub.knots.size() < 2) continue;
            const size_t n = sub.knots.size();
            std::vector<std::pair<float, float>> pts;
            pts.reserve(n * 2 + 2);
            for (size_t i = 0; i < n; ++i) {
                const Knot& a = sub.knots[i];
                const Knot& b = sub.knots[(i + 1) % n];
                if (pts.empty()) {
                    float px = 0, py = 0;
                    if (!map(a.ax, a.ay, px, py)) return std::nullopt;
                    pts.push_back({px, py});
                }
                if (areaSame(a.ox, a.oy, a.ax, a.ay) && areaSame(b.ix, b.iy, b.ax, b.ay)) {
                    float px = 0, py = 0;
                    if (!map(b.ax, b.ay, px, py)) return std::nullopt;
                    pts.push_back({px, py});
                } else {
                    for (size_t j = 1; j <= AREA_CURVE_PIECES; ++j) {
                        double cx = 0, cy = 0;
                        areaCubic(a.ax, a.ay, a.ox, a.oy, b.ix, b.iy, b.ax, b.ay, (double)j / (double)AREA_CURVE_PIECES, cx, cy);
                        float px = 0, py = 0;
                        if (!map(cx, cy, px, py)) return std::nullopt;
                        pts.push_back({px, py});
                    }
                }
                if (shape.edges.size() + pts.size() > MAX_EDGES) return std::nullopt;
            }
            if (!pts.empty()) pts.push_back(pts.front());
            for (size_t k = 0; k + 1 < pts.size(); ++k) {
                const float x0 = pts[k].first, y0 = pts[k].second;
                const float x1 = pts[k + 1].first, y1 = pts[k + 1].second;
                shape.edges.push_back({x0, y0, x1, y1, std::min(y0, y1), std::max(y0, y1)});
            }
            if (shape.edges.size() > MAX_EDGES) return std::nullopt;
        }
        if (shape.edges.size() == start) continue;
        if (shape.comps.size() >= MAX_COMPONENTS) return std::nullopt;
        std::sort(shape.edges.begin() + (std::ptrdiff_t)start, shape.edges.end(),
                  [](const Edge& a, const Edge& b) { return a.lo < b.lo; });
        float maxH = 0.0f;
        for (size_t k = start; k < shape.edges.size(); ++k) maxH = std::max(maxH, shape.edges[k].hi - shape.edges[k].lo);
        shape.comps.push_back({op, start, shape.edges.size(), maxH});
    }
    float b[4] = {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    for (const auto& e : shape.edges) {
        b[0] = std::min({b[0], e.x0, e.x1}); b[1] = std::min({b[1], e.y0, e.y1});
        b[2] = std::max({b[2], e.x0, e.x1}); b[3] = std::max({b[3], e.y0, e.y1});
    }
    if (shape.edges.empty() || !(b[2] - b[0] >= 1.0f && b[3] - b[1] >= 1.0f)) return std::nullopt;
    for (int i = 0; i < 4; ++i) shape.bounds[i] = b[i];
    return shape;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::candidates)
static std::pair<size_t, size_t> areaCandidates(const AreaShape& shape, const AreaShape::Component& c, float ya, float yb) {
    const auto begin = shape.edges.begin() + (std::ptrdiff_t)c.start;
    const auto end = shape.edges.begin() + (std::ptrdiff_t)c.end;
    const float slack = (std::fabs(ya) + c.maxH) * 1e-6f + 1e-3f;
    const float loLimit = ya - c.maxH - slack;
    const auto fromIt = std::partition_point(begin, end, [loLimit](const AreaShape::Edge& e) { return e.lo < loLimit; });
    const auto toIt = std::partition_point(begin, end, [yb](const AreaShape::Edge& e) { return e.lo <= yb; });
    const size_t from = (size_t)(fromIt - shape.edges.begin());
    const size_t to = std::max(from, (size_t)(toIt - shape.edges.begin()));
    return {from, to};
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::component_intervals)
static std::vector<std::pair<float, float>> areaComponentIntervals(const AreaShape& shape, const AreaShape::Component& c, float y) {
    std::vector<std::pair<float, int>> xs;
    const auto range = areaCandidates(shape, c, y, y);
    for (size_t k = range.first; k < range.second; ++k) {
        const AreaShape::Edge& e = shape.edges[k];
        if (e.lo <= y && y < e.hi) {
            const int dir = e.y0 < e.y1 ? 1 : -1;
            const float t = (y - e.y0) / (e.y1 - e.y0);
            xs.push_back({e.x0 + t * (e.x1 - e.x0), dir});
        }
    }
    std::sort(xs.begin(), xs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::pair<float, float>> out;
    auto filled = [&](int winding) { return shape.evenOdd ? ((winding & 1) != 0) : (winding != 0); };
    int winding = 0; float start = 0.0f;
    for (const auto& item : xs) {
        const bool was = filled(winding);
        winding += item.second;
        const bool now = filled(winding);
        if (!was && now) start = item.first;
        else if (was && !now && item.first > start) out.push_back({start, item.first});
    }
    return out;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::intervals_at)
static std::vector<std::pair<float, float>> areaIntervalsAt(const AreaShape& shape, float y) {
    std::vector<std::pair<float, float>> acc;
    for (const auto& c : shape.comps) {
        const auto v = areaComponentIntervals(shape, c, y);
        switch (c.op) {
        case PATH_SUBTRACT: acc = areaBoolean(acc, v, [](bool a, bool b) { return a && !b; }); break;
        case PATH_INTERSECT: acc = areaBoolean(acc, v, [](bool a, bool b) { return a && b; }); break;
        case PATH_EXCLUDE: acc = areaBoolean(acc, v, [](bool a, bool b) { return a != b; }); break;
        default: acc = areaBoolean(acc, v, [](bool a, bool b) { return a || b; }); break;
        }
    }
    return acc;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::swept)
static std::vector<std::pair<float, float>> areaSwept(const AreaShape& shape, const AreaShape::Component& c, float y0, float y1) {
    std::vector<std::pair<float, float>> v;
    const auto range = areaCandidates(shape, c, y0, y1);
    for (size_t k = range.first; k < range.second; ++k) {
        const AreaShape::Edge& e = shape.edges[k];
        if (e.hi < y0 || e.lo > y1) continue;
        if (e.lo == e.hi) {
            if (e.lo > y0 && e.lo < y1) v.push_back({std::min(e.x0, e.x1), std::max(e.x0, e.x1)});
            continue;
        }
        auto at = [&](float y) { return e.x0 + (y - e.y0) / (e.y1 - e.y0) * (e.x1 - e.x0); };
        const float xa = at(std::max(e.lo, y0)), xb = at(std::min(e.hi, y1));
        v.push_back({std::min(xa, xb), std::max(xa, xb)});
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::pair<float, float>> out;
    for (const auto& s : v) {
        if (!out.empty() && s.first <= out.back().second) out.back().second = std::max(out.back().second, s.second);
        else out.push_back(s);
    }
    return out;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::spans)
std::vector<std::pair<float, float>> AreaShape::spans(float y0, float y1, float minWidth) const {
    if (!std::isfinite(y0) || !std::isfinite(y1) || y1 < y0) return {};
    const float mid = y0 + (y1 - y0) * 0.5f;
    std::vector<std::pair<float, float>> whole, ever, moreWhole, moreEver;
    for (const auto& c : comps) {
        const auto inside = areaComponentIntervals(*this, c, mid);
        const auto sweptEdges = areaSwept(*this, c, y0, y1);
        const auto w = areaBoolean(inside, sweptEdges, [](bool a, bool b) { return a && !b; });
        const auto e = areaBoolean(inside, sweptEdges, [](bool a, bool b) { return a || b; });
        if (c.op == PATH_COMBINE || c.op == PATH_JOIN) {
            moreWhole.insert(moreWhole.end(), w.begin(), w.end());
            moreEver.insert(moreEver.end(), e.begin(), e.end());
            continue;
        }
        whole = unionAll(std::move(whole), moreWhole);
        ever = unionAll(std::move(ever), moreEver);
        if (c.op == PATH_SUBTRACT) {
            whole = areaBoolean(whole, e, [](bool a, bool b) { return a && !b; });
            ever = areaBoolean(ever, w, [](bool a, bool b) { return a && !b; });
        } else if (c.op == PATH_INTERSECT) {
            whole = areaBoolean(whole, w, [](bool a, bool b) { return a && b; });
            ever = areaBoolean(ever, e, [](bool a, bool b) { return a && b; });
        } else if (c.op == PATH_EXCLUDE) {
            const auto both = areaBoolean(whole, w, [](bool a, bool b) { return a && b; });
            const auto x = areaBoolean(areaBoolean(whole, e, [](bool a, bool b) { return a && !b; }),
                                       areaBoolean(w, ever, [](bool a, bool b) { return a && !b; }),
                                       [](bool a, bool b) { return a || b; });
            ever = areaBoolean(areaBoolean(ever, e, [](bool a, bool b) { return a || b; }), both,
                               [](bool a, bool b) { return a && !b; });
            whole = x;
        }
    }
    auto merged = unionAll(std::move(whole), moreWhole);
    std::vector<std::pair<float, float>> out;
    for (const auto& s : merged) if (s.second - s.first >= minWidth) out.push_back(s);
    return out;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::next_row)
bool AreaShape::nextRow(float from, float ascent, float descent, float minWidth,
                        float& outBaseline, std::vector<std::pair<float, float>>& outSpans) const {
    if (!std::isfinite(from) || !std::isfinite(ascent) || !std::isfinite(descent)) return false;
    const float start = std::max(from, bounds[1] + ascent);
    const float step = std::max((bounds[3] - bounds[1]) / 512.0f, 0.5f);
    float b = start;
    for (size_t iter = 0; iter < AREA_MAX_ROW_STEPS; ++iter) {
        if (b + descent > bounds[3]) return false;
        auto s = spans(b - ascent, b + descent, minWidth);
        if (!s.empty()) {
            outBaseline = b;
            outSpans = std::move(s);
            return true;
        }
        b += step;
    }
    return false;
}

// after PhotoCraft (crates/text/src/area.rs AreaShape::contains)
bool AreaShape::contains(float x, float y) const {
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    const auto iv = areaIntervalsAt(*this, y);
    for (const auto& s : iv) if (s.first <= x && x < s.second) return true;
    return false;
}

// after PhotoCraft (crates/engine/src/cmd/type_area_cmds.rs fill_path): map a document-space path into
// the text layer's local space and turn it into area type, rejecting bad or over-complex paths.
bool typeFillPath(Text& t, const BezierPath& source, bool evenOdd) {
    size_t totalKnots = 0;
    for (const auto& sp : source) {
        if (sp.knots.size() > AreaShape::MAX_KNOTS - totalKnots) return false;
        totalKnots += sp.knots.size();
    }
    const float sx = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
    const float sy = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
    const float angle = (std::isfinite(t.rotation) ? t.rotation : 0.0f) * 0.017453292519943295f;
    const float cs = std::cos(angle), sn = std::sin(angle);
    auto toLocal = [&](float px, float py, float& lx, float& ly) {
        const float dx = px - t.x, dy = py - t.y;
        lx = (cs * dx + sn * dy) / sx;
        ly = (-sn * dx + cs * dy) / sy;
    };
    BezierPath local = source;
    for (auto& sp : local) {
        for (auto& k : sp.knots) {
            toLocal(k.ax, k.ay, k.ax, k.ay);
            toLocal(k.ix, k.iy, k.ix, k.iy);
            toLocal(k.ox, k.oy, k.ox, k.oy);
        }
    }
    if (!AreaShape::create(local, t.vertical, evenOdd).has_value()) return false;
    t.path = std::move(local);
    t.areaText = true;
    t.areaEvenOdd = evenOdd;
    t.pathText = false; t.pathFlip = false; t.pathStart = 0; t.pathEnd = -1;
    t.boxWidth = 0; t.boxHeight = 0;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs detach_from_path): release path text to
// point text, or release area type to a paragraph box over the path's bounds.
bool typeDetachFromPath(Text& t) {
    if (t.areaText) {
        float b[4] = {};
        if (!AreaShape::pathBounds(t.path, b)) return false;
        const float sx = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
        const float sy = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
        const float angle = (std::isfinite(t.rotation) ? t.rotation : 0.0f) * 0.017453292519943295f;
        const float cs = std::cos(angle), sn = std::sin(angle);
        const float dx = b[0] * sx, dy = b[1] * sy;
        t.x += cs * dx - sn * dy;
        t.y += sn * dx + cs * dy;
        t.boxWidth = std::max(1.0f, b[2] - b[0]);
        t.boxHeight = std::max(1.0f, b[3] - b[1]);
        t.areaText = false; t.areaEvenOdd = false;
        t.path.clear();
        return true;
    }
    if (t.pathText) {
        const TextPathMetric metric = pathMetric(t);
        float px = 0, py = 0, tx = 0, ty = 0;
        if (metric.sample(t.pathStart, px, py, tx, ty)) { t.x = px; t.y = py; }
        t.pathText = false; t.pathFlip = false; t.pathStart = 0; t.pathEnd = -1;
        t.path.clear();
        return true;
    }
    return false;
}

// after PhotoCraft (crates/text/src/layout/area.rs AreaRows): lazy sequence of baselines & spans inside AreaShape.
struct AreaRows {
    static constexpr size_t MAX_AREA_ROWS = 4096;
    const AreaShape* area = nullptr;
    float ascent = 0, descent = 0, leading = 0;
    float minWidth = 1.0f;
    float next = 0;
    std::vector<std::pair<float, std::vector<std::pair<float, float>>>> rows;
    bool done = false;

    const std::pair<float, std::vector<std::pair<float, float>>>* get(size_t i) {
        while (rows.size() <= i && !done) {
            float b = 0;
            std::vector<std::pair<float, float>> sp;
            if (rows.size() < MAX_AREA_ROWS && area->nextRow(next, ascent, descent, minWidth, b, sp)) {
                next = b + leading;
                rows.push_back({b, std::move(sp)});
            } else {
                done = true;
            }
        }
        return i < rows.size() ? &rows[i] : nullptr;
    }

    bool firstFit(size_t row, size_t span, float width, float inset, size_t& outRow, size_t& outSpan) {
        size_t r = row, first = span;
        while (const auto* rowData = get(r)) {
            const auto& sp = rowData->second;
            for (size_t j = first; j < sp.size(); ++j) {
                if (sp[j].second - sp[j].first - inset + 0.5f >= width) {
                    outRow = r; outSpan = j;
                    return true;
                }
            }
            ++r;
            first = 0;
        }
        return false;
    }
};

struct AreaLineSlot {
    std::vector<TextGlyph> glyphs;
    size_t paragraph = 0;
    size_t startByte = 0, endByte = 0;
    float baseline = 0, spanX0 = 0, spanX1 = 0, avail = 0;
    float ascent = 0, descent = 0;
    bool firstInParagraph = false, lastInParagraph = false;
};

// after PhotoCraft (crates/text/src/layout/shaping.rs Para::new, layout/lines.rs, layout.rs):
// Unicode Bidirectional Algorithm (UAX #9) paragraph direction resolution (P2/P3), weak/neutral
// type resolution (W1-W7, N1-N2, I1-I2), per-line reordering (L1/L2) and bracket mirroring (L4).
enum BidiClass : uint8_t {
    BIDI_L = 0, BIDI_R, BIDI_AL, BIDI_EN, BIDI_ES, BIDI_ET, BIDI_AN, BIDI_CS, BIDI_NSM, BIDI_WS, BIDI_ON, BIDI_BN
};
static BidiClass bidiClassify(uint32_t cp) {
    if (cp == 0x200E) return BIDI_L;
    if (cp == 0x200F) return BIDI_R;
    if (cp == 0x061C) return BIDI_AL;
    if (cp == ' ' || cp == '\t' || cp == '\f' || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x3000) return BIDI_WS;
    if ((cp >= 0x200B && cp <= 0x200D) || cp == 0xFEFF) return BIDI_BN;
    if (cp >= '0' && cp <= '9') return BIDI_EN;
    if (cp == '+' || cp == '-') return BIDI_ES;
    if (cp == '#' || cp == '$' || cp == '%' || cp == 0x00A2 || cp == 0x00A3 || cp == 0x00A4 || cp == 0x00A5 || cp == 0x00B0 || cp == 0x20AC) return BIDI_ET;
    if (cp == ',' || cp == '.' || cp == ':' || cp == '/' || cp == 0x00A0) return BIDI_CS;
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF ||
        cp == 0x05C1 || cp == 0x05C2 || cp == 0x05C4 || cp == 0x05C5 || cp == 0x05C7 ||
        (cp >= 0x0610 && cp <= 0x061A) || (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670) return BIDI_NSM;
    if ((cp >= 0x0660 && cp <= 0x0669) || cp == 0x066B || cp == 0x066C) return BIDI_AN;
    if (cp >= 0x06F0 && cp <= 0x06F9) return BIDI_EN;
    if ((cp >= 0x0590 && cp <= 0x05FF) || (cp >= 0x0700 && cp <= 0x074F) || (cp >= 0x0780 && cp <= 0x085F) ||
        (cp >= 0xFB1D && cp <= 0xFB4F)) return BIDI_R;
    if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) || (cp >= 0x0870 && cp <= 0x08FF) ||
        (cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF)) return BIDI_AL;
    if ((cp >= 0x0021 && cp <= 0x002F) || (cp >= 0x003A && cp <= 0x0040) || (cp >= 0x005B && cp <= 0x0060) ||
        (cp >= 0x007B && cp <= 0x007E) || (cp >= 0x00A1 && cp <= 0x00BF) || (cp >= 0x2010 && cp <= 0x205E)) return BIDI_ON;
    return BIDI_L;
}
static int bidiMirror(int cp) {
    switch (cp) {
        case '(': return ')'; case ')': return '(';
        case '[': return ']'; case ']': return '[';
        case '{': return '}'; case '}': return '{';
        case '<': return '>'; case '>': return '<';
        case 0x00AB: return 0x00BB; case 0x00BB: return 0x00AB;
        case 0x2039: return 0x203A; case 0x203A: return 0x2039;
        default: return cp;
    }
}
static void bidiResolveParagraph(const std::vector<TextGlyph>& glyphs, TextDirection dir, uint8_t& outBase,
                                 std::vector<uint8_t>& charLevel, std::vector<uint8_t>& charClass) {
    const size_t n = glyphs.size();
    std::vector<BidiClass> cls(n);
    for (size_t i = 0; i < n; ++i) {
        cls[i] = bidiClassify((uint32_t)glyphs[i].codepoint);
        if (glyphs[i].character < charClass.size()) charClass[glyphs[i].character] = (uint8_t)cls[i];
    }
    if (dir == TextDirection::Ltr) outBase = 0;
    else if (dir == TextDirection::Rtl) outBase = 1;
    else {
        outBase = 0;
        for (BidiClass c : cls) {
            if (c == BIDI_L) { outBase = 0; break; }
            if (c == BIDI_R || c == BIDI_AL) { outBase = 1; break; }
        }
    }
    if (n == 0) return;
    const BidiClass sos = outBase ? BIDI_R : BIDI_L;
    const BidiClass eos = sos;
    BidiClass prev = sos;
    for (size_t i = 0; i < n; ++i) {
        if (cls[i] == BIDI_NSM) cls[i] = prev;
        else if (cls[i] != BIDI_BN) prev = cls[i];
    }
    BidiClass lastStrong = sos;
    for (size_t i = 0; i < n; ++i) {
        if (cls[i] == BIDI_L || cls[i] == BIDI_R || cls[i] == BIDI_AL) lastStrong = cls[i];
        else if (cls[i] == BIDI_EN && lastStrong == BIDI_AL) cls[i] = BIDI_AN;
    }
    for (size_t i = 0; i < n; ++i) if (cls[i] == BIDI_AL) cls[i] = BIDI_R;
    for (size_t i = 1; i + 1 < n; ++i) {
        if (cls[i] == BIDI_ES && cls[i - 1] == BIDI_EN && cls[i + 1] == BIDI_EN) cls[i] = BIDI_EN;
        else if (cls[i] == BIDI_CS && cls[i - 1] == cls[i + 1] && (cls[i - 1] == BIDI_EN || cls[i - 1] == BIDI_AN)) cls[i] = cls[i - 1];
    }
    for (size_t i = 0; i < n; ++i) {
        if (cls[i] != BIDI_ET) continue;
        size_t j = i;
        while (j < n && cls[j] == BIDI_ET) ++j;
        const bool touch = (i > 0 && cls[i - 1] == BIDI_EN) || (j < n && cls[j] == BIDI_EN);
        if (touch) for (size_t k = i; k < j; ++k) cls[k] = BIDI_EN;
        i = j - 1;
    }
    for (size_t i = 0; i < n; ++i)
        if (cls[i] == BIDI_ES || cls[i] == BIDI_ET || cls[i] == BIDI_CS) cls[i] = BIDI_ON;
    lastStrong = sos;
    for (size_t i = 0; i < n; ++i) {
        if (cls[i] == BIDI_L || cls[i] == BIDI_R) lastStrong = cls[i];
        else if (cls[i] == BIDI_EN && lastStrong == BIDI_L) cls[i] = BIDI_L;
    }
    auto strongOf = [](BidiClass c) -> BidiClass { return c == BIDI_L ? BIDI_L : BIDI_R; };
    auto isNeutral = [](BidiClass c) { return c == BIDI_WS || c == BIDI_ON || c == BIDI_BN; };
    for (size_t i = 0; i < n; ++i) {
        if (!isNeutral(cls[i])) continue;
        size_t j = i;
        while (j < n && isNeutral(cls[j])) ++j;
        const BidiClass before = i > 0 ? strongOf(cls[i - 1]) : sos;
        const BidiClass after = j < n ? strongOf(cls[j]) : eos;
        const BidiClass resolved = (before == after) ? before : sos;
        for (size_t k = i; k < j; ++k) cls[k] = resolved;
        i = j - 1;
    }
    for (size_t i = 0; i < n; ++i) {
        uint8_t lvl = outBase;
        if (outBase == 0) {
            if (cls[i] == BIDI_R) lvl = 1;
            else if (cls[i] == BIDI_AN || cls[i] == BIDI_EN) lvl = 2;
        } else {
            if (cls[i] == BIDI_L || cls[i] == BIDI_EN || cls[i] == BIDI_AN) lvl = 2;
        }
        if (glyphs[i].character < charLevel.size()) charLevel[glyphs[i].character] = lvl;
    }
}
static void bidiLineVisualOrder(const std::vector<TextGlyph>& line, uint8_t baseLevel,
                                const std::vector<uint8_t>& charLevel, const std::vector<uint8_t>& charClass,
                                std::vector<size_t>& outOrder, std::vector<bool>& outRtl) {
    const size_t n = line.size();
    outOrder.resize(n);
    outRtl.resize(n);
    if (n == 0) return;
    std::vector<uint8_t> lvls(n, baseLevel);
    uint8_t maxLvl = baseLevel;
    for (size_t i = 0; i < n; ++i) {
        if (line[i].character < charLevel.size()) lvls[i] = charLevel[line[i].character];
        outOrder[i] = i;
    }
    for (size_t i = n; i > 0; --i) {
        const uint8_t c = line[i - 1].character < charClass.size() ? charClass[line[i - 1].character] : (uint8_t)BIDI_L;
        if (c == BIDI_WS || c == BIDI_BN) lvls[i - 1] = baseLevel;
        else break;
    }
    for (size_t i = 0; i < n; ++i) {
        outRtl[i] = (lvls[i] & 1) != 0;
        if (lvls[i] > maxLvl) maxLvl = lvls[i];
    }
    for (uint8_t lvl = maxLvl; lvl >= 1; --lvl) {
        size_t i = 0;
        while (i < n) {
            if (lvls[outOrder[i]] < lvl) { ++i; continue; }
            size_t j = i;
            while (j < n && lvls[outOrder[j]] >= lvl) ++j;
            std::reverse(outOrder.begin() + (std::ptrdiff_t)i, outOrder.begin() + (std::ptrdiff_t)j);
            i = j;
        }
    }
}

// the text drawn without Warp Text; logical: its lines' extent in text space before the layer's transform (PhotoCraft's
// TextLayout::bounds: each line from its start to its end, ascent above the baseline to descent below)
static bool textCoverageFlat(const Text& t, int w, int h, std::vector<float>& cov, float box[4], float dpi, float logical[4],
                             TextLayoutInfo* layoutOut = nullptr, bool rasterize = true) {
    logical[0] = logical[1] = 1e9f; logical[2] = logical[3] = -1e9f;
    auto extend = [&](float x0, float y0, float x1, float y1) {
        logical[0] = std::min(logical[0], std::min(x0, x1)); logical[1] = std::min(logical[1], std::min(y0, y1));
        logical[2] = std::max(logical[2], std::max(x0, x1)); logical[3] = std::max(logical[3], std::max(y0, y1));
    };
    if (rasterize) cov.assign((size_t)w * h, 0.0f);
    if (layoutOut) { layoutOut->lines.clear(); layoutOut->clusters.clear(); layoutOut->glyphPos.clear(); }
    box[0] = t.x; box[1] = t.y; box[2] = t.x; box[3] = t.y;
    Loaded* F = fontFor(t.font.empty() ? defaultFont() : t.font);
    if (!F) return false;
    const stbtt_fontinfo* fi = &F->info;
    const float scale = stbtt_ScaleForPixelHeight(fi, std::max(1.0f, t.size));
    const float transformX = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
    const float transformY = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
    const float rotation = std::isfinite(t.rotation) ? t.rotation : 0.0f;
    const float pointsToPixels=std::isfinite(dpi)&&dpi>0?dpi/72.0f:1.0f;
    int asc, desc, gap; stbtt_GetFontVMetrics(fi, &asc, &desc, &gap);
    const auto styles = t.characterStyles();
    TextStyle fallback; fallback.font=t.font; fallback.size=t.size; fallback.tracking=t.tracking; fallback.leading=t.leading;
    auto lines = linesOf(t.str,styles);
    const auto normalizedParagraphs = t.normalizedParagraphs();
    std::vector<ParagraphStyle> paragraphStyles;
    std::vector<size_t> paragraphIndexes;
    paragraphStyles.reserve(styles.size());
    paragraphIndexes.reserve(styles.size());
    size_t byte = 0, run = 0, runEnd = normalizedParagraphs.empty() ? 0 : normalizedParagraphs[0].bytes;
    size_t paragraphIndex = 0;
    std::vector<std::pair<size_t, size_t>> paraByteRanges;
    size_t paraStartByte = 0;
    for (size_t character = 0; character < styles.size() && byte < t.str.size(); ++character) {
        while (run + 1 < normalizedParagraphs.size() && byte >= runEnd) {
            ++run;
            runEnd += normalizedParagraphs[run].bytes;
        }
        ParagraphStyle style = normalizedParagraphs.empty() ? ParagraphStyle{} : normalizedParagraphs[run].style;
        if (t.paragraphs.empty()) style.align = t.align;
        paragraphStyles.push_back(style);
        paragraphIndexes.push_back(paragraphIndex);
        size_t length = 0;
        const uint32_t cp = utf8CodePoint(t.str, byte, length);
        const size_t nextByte = byte + std::max<size_t>(1, length);
        if (cp == '\n') {
            paraByteRanges.push_back({paraStartByte, byte});
            paraStartByte = nextByte;
            ++paragraphIndex;
        }
        byte = nextByte;
    }
    paraByteRanges.push_back({paraStartByte, t.str.size()});
    std::vector<uint8_t> charBidiLevel(styles.size(), 0);
    std::vector<uint8_t> charBidiClass(styles.size(), 0);
    std::vector<uint8_t> paraBaseLevel(lines.size(), 0);
    if (!t.vertical) {
        for (size_t pi = 0; pi < lines.size(); ++pi) {
            TextDirection dir = TextDirection::Auto;
            if (!lines[pi].empty() && lines[pi].front().character < paragraphStyles.size()) {
                dir = paragraphStyles[lines[pi].front().character].direction;
            } else {
                const size_t pStart = pi < paraByteRanges.size() ? paraByteRanges[pi].first : t.str.size();
                size_t acc = 0;
                for (const auto& pr : normalizedParagraphs) {
                    dir = pr.style.direction;
                    if (pStart < acc + pr.bytes) break;
                    acc += pr.bytes;
                }
            }
            bidiResolveParagraph(lines[pi], dir, paraBaseLevel[pi], charBidiLevel, charBidiClass);
            gsubShapeGlyphs(lines[pi], styles, fallback, t.font);
        }
    }
    const std::optional<AreaShape> areaShape = (t.areaText && !t.pathText)
        ? AreaShape::create(t.path, t.vertical, t.areaEvenOdd)
        : std::nullopt;
    const float tabInterval = 36.0f * (std::isfinite(dpi) && dpi > 0 ? dpi : 72.0f) / 72.0f;
    if (!t.vertical && !areaShape.has_value()) wrapLines(lines, styles, fallback, t.font, t.boxWidth,
        tabInterval, paragraphStyles, pointsToPixels);
    const TextPathMetric path = t.pathText ? pathMetric(t) : TextPathMetric();
    const bool pathOn = t.pathText && !t.vertical && path.length > 0;
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    auto blit = [&](int cp, float gx, float gy, const stbtt_fontinfo* glyphFi, float glyphScale, float fontSize,
                    size_t characterIndex,float advanceWidth,int strikePosition,int strikeSize,
                    float horizontalScale, float verticalScale, float baselineShift, bool shiftAlongX,
                    bool fauxBold, bool fauxItalic, bool underline, bool strikethrough,
                    float pathCenter = std::numeric_limits<float>::quiet_NaN(), int glyphId = -1) {   // one glyph, its origin at (gx, gy) (the baseline)
        if (!rasterize) return;
        if (cp == 0x200E || cp == 0x200F || cp == 0x061C) return;
        const float sx = gx - std::floor(gx);
        int x0, y0, x1, y1;
        const float rasterScaleX=glyphScale*horizontalScale,rasterScaleY=glyphScale*verticalScale;
        const int gid = glyphId >= 0 ? glyphId : stbtt_FindGlyphIndex(glyphFi, cp);
        stbtt_GetGlyphBitmapBoxSubpixel(glyphFi, gid, rasterScaleX, rasterScaleY, sx, 0, &x0, &y0, &x1, &y1);
        const int bw = x1 - x0, bh = y1 - y0;
        if (bw <= 0 || bh <= 0) return;
        std::vector<unsigned char> bm((size_t)bw * bh);
        stbtt_MakeGlyphBitmapSubpixel(glyphFi, bm.data(), bw, bh, bw, rasterScaleX, rasterScaleY, sx, 0, gid);
        int italicLeft=0,italicRight=0;
        const float shear=fauxItalic?std::tan(12.0f*0.017453292519943295f):0.0f;
        if(fauxItalic){
            const float a=-shear*y0,b=-shear*(y0+bh);
            italicLeft=(int)std::ceil(std::max(0.0f,-std::min(a,b)));
            italicRight=(int)std::ceil(std::max(0.0f,std::max(a,b)));
        }
        std::vector<unsigned char> sheared;
        int shearedW=bw+italicLeft+italicRight;
        if(fauxItalic){
            sheared.assign((size_t)shearedW*bh,0);
            for(int yy=0;yy<bh;++yy){
                const int move=italicLeft+(int)std::lround(-shear*(y0+yy));
                for(int xx=0;xx<bw;++xx){const unsigned char a=bm[(size_t)yy*bw+xx];unsigned char& b=sheared[(size_t)yy*shearedW+move+xx];b=std::max(a,b);}
            }
            bm=std::move(sheared);
        }
        const float baseBoldRadius=std::max(fontSize/72.0f,std::min(fontSize/40.0f,.45f));
        const float radiusX=fauxBold?baseBoldRadius*horizontalScale:0.0f;
        const float radiusY=fauxBold?baseBoldRadius*verticalScale:0.0f;
        const int boldPadX=fauxBold?(int)std::ceil(radiusX):0;
        const int boldPadY=fauxBold?(int)std::ceil(radiusY):0;
        if(fauxBold){
            const int sourceW=shearedW,sourceH=bh,outW=sourceW+2*boldPadX,outH=sourceH+2*boldPadY;
            std::vector<unsigned char> bold((size_t)outW*outH,0);
            auto sample=[&](float x,float y){
                const int x0=(int)std::floor(x),y0=(int)std::floor(y);const float fx=x-x0,fy=y-y0;
                auto at=[&](int px,int py){return px<0||px>=sourceW||py<0||py>=sourceH?0.0f:(float)bm[(size_t)py*sourceW+px];};
                const float top=at(x0,y0)*(1-fx)+at(x0+1,y0)*fx,bottom=at(x0,y0+1)*(1-fx)+at(x0+1,y0+1)*fx;
                return top*(1-fy)+bottom*fy;
            };
            for(int yy=0;yy<outH;++yy)for(int xx=0;xx<outW;++xx){
                float alpha=sample((float)(xx-boldPadX),(float)(yy-boldPadY));
                for(int ring=1;ring<=4;++ring){
                    const float radius=ring*.25f;
                    for(int angle=0;angle<24;++angle){
                        const float theta=angle*6.28318530718f/24.0f;
                        const float dx=std::cos(theta)*radiusX*radius,dy=std::sin(theta)*radiusY*radius;
                        alpha=std::max(alpha,sample(xx-boldPadX-dx,yy-boldPadY-dy));
                    }
                }
                bold[(size_t)yy*outW+xx]=(unsigned char)std::clamp((int)std::lround(alpha),0,255);
            }
            bm=std::move(bold);
        }
        const int drawW=bw+italicLeft+italicRight+2*boldPadX,drawH=bh+2*boldPadY;
        if(shiftAlongX)gx+=baselineShift;else if(!pathOn)gy-=baselineShift;
        const int ox = (int)std::floor(gx) + x0-italicLeft-boldPadX, oy = (int)std::round(gy) + y0-boldPadY;
        const float angle = rotation * 0.017453292519943295f, cs = std::cos(angle), sn = std::sin(angle);
        auto transform = [&](float x, float y) {
            const float dx = (x - t.x) * transformX, dy = (y - t.y) * transformY;
            return std::pair<float, float>(t.x + cs * dx - sn * dy, t.y + sn * dx + cs * dy);
        };
        auto paintQuad = [&](const std::array<std::pair<float,float>,4>& p) {
            float left=p[0].first,right=left,top=p[0].second,bottom=top;
            for(const auto& q:p){left=std::min(left,q.first);right=std::max(right,q.first);top=std::min(top,q.second);bottom=std::max(bottom,q.second);}
            minX=std::min(minX,left);maxX=std::max(maxX,right);minY=std::min(minY,top);maxY=std::max(maxY,bottom);
            const auto e1=std::pair<float,float>{p[1].first-p[0].first,p[1].second-p[0].second};
            const auto e2=std::pair<float,float>{p[3].first-p[0].first,p[3].second-p[0].second};
            const float det=e1.first*e2.second-e1.second*e2.first;if(std::fabs(det)<1e-8f)return;
            for(int py=std::max(0,(int)std::floor(top));py<std::min(h,(int)std::ceil(bottom));++py)
                for(int px=std::max(0,(int)std::floor(left));px<std::min(w,(int)std::ceil(right));++px){
                    int inside=0;
                    for(float oySample:{.125f,.375f,.625f,.875f})for(float oxSample:{.125f,.375f,.625f,.875f}){
                        const float qx=px+oxSample-p[0].first,qy=py+oySample-p[0].second;
                        const float u=(qx*e2.second-qy*e2.first)/det,v=(e1.first*qy-e1.second*qx)/det;
                        if(u>=0&&u<=1&&v>=0&&v<=1)++inside;
                    }
                    if(inside){float& out=cov[(size_t)py*w+px];out=std::max(out,inside/16.0f);}
                }
        };
        auto decoration = [&](float offset, float thickness) {
            const float down=offset-(pathOn?baselineShift:0.0f);
            std::array<std::pair<float,float>,4> quad;
            if(pathOn&&std::isfinite(pathCenter)){
                float cx=0,cy=0,tx=0,ty=0;
                if(!path.sample(t.pathStart+pathCenter,cx,cy,tx,ty))return;
                const float nx=-ty,ny=tx,half=advanceWidth*.5f;
                auto point=[&](float along,float localDown){return transform(cx+tx*along+nx*localDown,cy+ty*along+ny*localDown);};
                quad={point(-half,down),point(half,down),point(half,down+thickness),point(-half,down+thickness)};
            }else{
                const float y=gy+down;
                quad={transform(gx,y),transform(gx+advanceWidth,y),transform(gx+advanceWidth,y+thickness),transform(gx,y+thickness)};
            }
            paintQuad(quad);
        };
        if (pathOn && std::isfinite(pathCenter)) {
            const float naturalSpan = path.closed ? path.length : std::max(0.0f, path.length - t.pathStart);
            const float allowedSpan = t.pathEnd >= 0 ? std::min(naturalSpan, t.pathEnd - t.pathStart) : naturalSpan;
            if (pathCenter < 0 || pathCenter > allowedSpan) return;
            float cx = 0, cy = 0, tx = 0, ty = 0;
            if (!path.sample(t.pathStart + pathCenter, cx, cy, tx, ty)) return;
            const float nx = -ty, ny = tx, centerX = (ox + ox + drawW) * 0.5f;
            float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
            for (int yy : {0, drawH}) for (int xx : {0, drawW}) {
                const float along = ox + xx - centerX, down = oy + yy - gy - (shiftAlongX?0:baselineShift);
                const auto transformed = transform(cx + tx * along + nx * down, cy + ty * along + ny * down);
                const float px = transformed.first, py = transformed.second;
                left = std::min(left, px); top = std::min(top, py); right = std::max(right, px); bottom = std::max(bottom, py);
            }
            minX = std::min(minX, left); minY = std::min(minY, top); maxX = std::max(maxX, right); maxY = std::max(maxY, bottom);
            for (int yy = 0; yy < drawH; ++yy) for (int xx = 0; xx < drawW; ++xx) {
                const float along = ox + xx + 0.5f - centerX, down = oy + yy + 0.5f - gy - (shiftAlongX?0:baselineShift);
                const auto transformed = transform(cx + tx * along + nx * down, cy + ty * along + ny * down);
                const int px = (int)std::floor(transformed.first), py = (int)std::floor(transformed.second);
                if (px < 0 || px >= w || py < 0 || py >= h) continue;
                const unsigned char alpha = bm[(size_t)yy * drawW + xx]; if (!alpha) continue;
                float& out = cov[(size_t)py * w + px]; out = std::min(1.0f, out + alpha / 255.0f);
            }
            if(!shiftAlongX&&(underline||strikethrough)){
                int underlinePos=0,underlineSize=0;
                const bool hasUnderline=stbtt_GetFontUnderlineMetrics(glyphFi,&underlinePos,&underlineSize)!=0;
                const float underlineScale=glyphScale*verticalScale;
                if(underline&&hasUnderline)decoration(-underlinePos*underlineScale,std::max(1.0f,underlineSize*underlineScale));
                if(strikethrough&&strikeSize>0)decoration(-strikePosition*underlineScale-strikeSize*underlineScale*.5f,strikeSize*underlineScale);
            }
            return;
        }
        const auto corners = {transform((float)ox, (float)oy), transform((float)(ox + drawW), (float)oy),
                              transform((float)(ox + drawW), (float)(oy + drawH)), transform((float)ox, (float)(oy + drawH))};
        float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
        for (const auto& p : corners) { left = std::min(left, p.first); top = std::min(top, p.second); right = std::max(right, p.first); bottom = std::max(bottom, p.second); }
        minX = std::min(minX, left); minY = std::min(minY, top); maxX = std::max(maxX, right); maxY = std::max(maxY, bottom);
        const int dx0 = std::max(0, (int)std::floor(left)), dy0 = std::max(0, (int)std::floor(top));
        const int dx1 = std::min(w, (int)std::ceil(right)), dy1 = std::min(h, (int)std::ceil(bottom));
        for (int cy = dy0; cy < dy1; ++cy) {
            for (int cx = dx0; cx < dx1; ++cx) {
                const float px = cx + 0.5f - t.x, py = cy + 0.5f - t.y;
                const float sourceX = t.x + (cs * px + sn * py) / transformX;
                const float sourceY = t.y + (-sn * px + cs * py) / transformY;
                const int bx = (int)std::floor(sourceX - ox), by = (int)std::floor(sourceY - oy);
                if (bx < 0 || bx >= drawW || by < 0 || by >= drawH) continue;
                const unsigned char alpha = bm[(size_t)by * drawW + bx];
                if (!alpha) continue;
                float& o = cov[(size_t)cy * w + cx];
                o = std::min(1.0f, o + alpha / 255.0f);
            }
        }
        if(!shiftAlongX&&(underline||strikethrough)){
            int underlinePos=0,underlineSize=0;
            const bool hasUnderline=stbtt_GetFontUnderlineMetrics(glyphFi,&underlinePos,&underlineSize)!=0;
            const float underlineScale=glyphScale*verticalScale;
            if(underline&&hasUnderline)decoration(-underlinePos*underlineScale,std::max(1.0f,underlineSize*underlineScale));
            if(strikethrough&&strikeSize>0)decoration(-strikePosition*underlineScale-strikeSize*underlineScale*.5f,strikeSize*underlineScale);
        }
    };
    auto loadedForGlyph = [&](const TextGlyph& glyph) {
        return fontForCodepoint(fontForStyle(styleForCharacter(styles, glyph.character, fallback), t.font), glyph.codepoint);
    };
    auto scaleForGlyph = [&](const TextGlyph& glyph) {
        return stbtt_ScaleForPixelHeight(&loadedForGlyph(glyph)->info,
            std::max(1.0f, styleForCharacter(styles, glyph.character, fallback).size*glyph.sizeScale));
    };
    if (areaShape.has_value()) {
        // after PhotoCraft (crates/text/src/layout/area.rs break_area, layout/shaping.rs break_lines,
        // layout/lines.rs place_line): lay out paragraphs row by row inside the closed path's spans.
        auto measureAdvances = [&](const std::vector<TextGlyph>& seg, float startPos) {
            if (!t.vertical) return glyphAdvances(seg, styles, fallback, t.font, tabInterval, startPos);
            std::vector<float> out(seg.size(), 0.0f);
            float pos = startPos;
            for (size_t i = 0; i < seg.size(); ++i) {
                if (seg[i].codepoint == '\t') out[i] = std::max(0.0f, nextTextTabStop(pos, tabInterval) - pos);
                else {
                    const TextStyle& st = styleForCharacter(styles, seg[i].character, fallback);
                    const float hs = std::isfinite(st.horizontalScale) && st.horizontalScale > 0 ? st.horizontalScale : 1.0f;
                    const float vs = std::isfinite(st.verticalScale) && st.verticalScale > 0 ? st.verticalScale : 1.0f;
                    const float gs = st.size * seg[i].sizeScale;
                    out[i] = gs * vs + st.tracking / 1000.0f * gs * hs;
                }
                pos += out[i];
            }
            return out;
        };
        bool hasPrevBaseline = false, areaFull = false;
        float prevBaseline = 0.0f, pendingSpace = 0.0f;
        for (size_t pi = 0; pi < lines.size() && !areaFull; ++pi) {
            const auto& source = lines[pi];
            const size_t pStart = pi < paraByteRanges.size() ? paraByteRanges[pi].first : t.str.size();
            const size_t pEnd = pi < paraByteRanges.size() ? paraByteRanges[pi].second : t.str.size();
            ParagraphStyle ps{};
            if (!source.empty() && source.front().character < paragraphStyles.size()) {
                ps = paragraphStyles[source.front().character];
            } else {
                size_t acc = 0;
                for (const auto& pr : normalizedParagraphs) {
                    ps = pr.style;
                    if (pStart < acc + pr.bytes) break;
                    acc += pr.bytes;
                }
                if (t.paragraphs.empty()) ps.align = t.align;
            }
            const TextStyle& firstStyle = !source.empty() ? styleForCharacter(styles, source.front().character, fallback) : fallback;
            float pAsc = 0.0f, pDesc = 0.0f, pLead = 0.0f, pHalf = 0.0f;
            for (const TextGlyph& g : source) {
                const TextStyle& st = styleForCharacter(styles, g.character, fallback);
                const float vs = std::isfinite(st.verticalScale) && st.verticalScale > 0 ? st.verticalScale : 1.0f;
                const float gs = st.size * g.sizeScale;
                pHalf = std::max(pHalf, gs * 0.5f);
                if (Loaded* loaded = loadedForGlyph(g)) {
                    int fa = 0, fd = 0, fg = 0; stbtt_GetFontVMetrics(&loaded->info, &fa, &fd, &fg);
                    const float sc = scaleForGlyph(g);
                    pAsc = std::max(pAsc, fa * sc * vs);
                    pDesc = std::max(pDesc, -fd * sc * vs);
                }
                const float lf = (st.leading == 1.2f && ps.autoLeading != 1.2f) ? ps.autoLeading : st.leading;
                pLead = std::max(pLead, std::max(0.5f, lf) * st.size * vs);
            }
            if (pLead <= 0.0f) {
                const float lf = (firstStyle.leading == 1.2f && ps.autoLeading != 1.2f) ? ps.autoLeading : firstStyle.leading;
                pLead = std::max(0.5f, lf) * firstStyle.size;
            }
            if (t.vertical) {
                const float half = pHalf > 0.0f ? pHalf : firstStyle.size * 0.5f;
                pAsc = half; pDesc = half;
            } else if (pAsc <= 0.0f && pDesc <= 0.0f) {
                pAsc = asc * scale; pDesc = -desc * scale;
            }
            const float spaceBefore = hasPrevBaseline ? ps.spaceBefore * pointsToPixels : 0.0f;
            const float from = hasPrevBaseline ? (prevBaseline + pLead + pendingSpace + spaceBefore)
                                               : (areaShape->bounds[1] + pAsc);
            const float startIndent = ps.startIndent * pointsToPixels;
            const float endIndent = ps.endIndent * pointsToPixels;
            const float firstIndent = ps.firstIndent * pointsToPixels;
            const float minWidth = std::max(1.0f, firstStyle.size);
            AreaRows rows{&*areaShape, pAsc, pDesc, pLead, minWidth, from, {}, false};
            AreaRows shapeRows{&*areaShape, pAsc, pDesc, pLead, minWidth, areaShape->bounds[1], {}, false};

            std::vector<AreaLineSlot> paraSlots;
            if (source.empty()) {
                const auto* r0 = rows.get(0);
                if (r0 && !r0->second.empty()) {
                    const auto sp = r0->second[0];
                    AreaLineSlot sl;
                    sl.paragraph = pi; sl.startByte = pStart; sl.endByte = pEnd;
                    sl.baseline = r0->first; sl.spanX0 = sp.first; sl.spanX1 = sp.second;
                    sl.avail = std::max(1.0f, (sp.second - sp.first) - startIndent - endIndent - firstIndent);
                    sl.ascent = pAsc; sl.descent = pDesc;
                    sl.firstInParagraph = true; sl.lastInParagraph = true;
                    paraSlots.push_back(std::move(sl));
                } else {
                    areaFull = true;
                }
            } else {
                size_t row = 0, span = 0;
                auto ensureSlot = [&]() -> bool {
                    while (true) {
                        const auto* rd = rows.get(row);
                        if (!rd) return false;
                        if (span < rd->second.size()) return true;
                        ++row; span = 0;
                    }
                };
                std::vector<TextGlyph> curLine;
                float curUsed = 0.0f;
                bool curFirstInPara = true;
                float slotBaseline = 0.0f, slotX0 = 0.0f, slotX1 = 0.0f, slotAvail = 0.0f;
                auto flushLine = [&](bool isLast) {
                    AreaLineSlot sl;
                    sl.glyphs = std::move(curLine);
                    curLine.clear();
                    sl.paragraph = pi;
                    sl.startByte = sl.glyphs.empty() ? pStart : sl.glyphs.front().byteStart;
                    sl.endByte = isLast ? pEnd : (sl.glyphs.empty() ? pStart : sl.glyphs.back().byteEnd);
                    sl.baseline = slotBaseline;
                    sl.spanX0 = slotX0; sl.spanX1 = slotX1; sl.avail = slotAvail;
                    sl.ascent = pAsc; sl.descent = pDesc;
                    sl.firstInParagraph = curFirstInPara;
                    sl.lastInParagraph = isLast;
                    paraSlots.push_back(std::move(sl));
                    curUsed = 0.0f;
                    curFirstInPara = false;
                    ++span;
                };
                size_t at = 0;
                while (at < source.size()) {
                    const size_t sepStart = at;
                    while (at < source.size() && (source[at].codepoint == ' ' || source[at].codepoint == '\t')) ++at;
                    if (at == source.size()) {
                        if (!curLine.empty()) flushLine(true);
                        else if (paraSlots.empty()) {
                            if (ensureSlot()) {
                                const auto* rd = rows.get(row);
                                const auto sp = rd->second[span];
                                slotBaseline = rd->first; slotX0 = sp.first; slotX1 = sp.second;
                                slotAvail = std::max(1.0f, (slotX1 - slotX0) - startIndent - endIndent - firstIndent);
                                flushLine(true);
                            } else {
                                areaFull = true;
                            }
                        } else {
                            paraSlots.back().endByte = pEnd;
                            paraSlots.back().lastInParagraph = true;
                        }
                        break;
                    }
                    size_t wordEnd = at;
                    while (wordEnd < source.size() && source[wordEnd].codepoint != ' ' && source[wordEnd].codepoint != '\t') ++wordEnd;
                    std::vector<TextGlyph> seps(source.begin() + (std::ptrdiff_t)sepStart, source.begin() + (std::ptrdiff_t)at);
                    std::vector<TextGlyph> word(source.begin() + (std::ptrdiff_t)at, source.begin() + (std::ptrdiff_t)wordEnd);
                    if (!curLine.empty()) {
                        const auto sepAdv = measureAdvances(seps, curUsed);
                        const float sepW = std::accumulate(sepAdv.begin(), sepAdv.end(), 0.0f);
                        const auto wordAdv = measureAdvances(word, curUsed + sepW);
                        const float wordW = std::accumulate(wordAdv.begin(), wordAdv.end(), 0.0f);
                        if (curUsed + sepW + wordW <= slotAvail + 0.5f) {
                            curLine.insert(curLine.end(), seps.begin(), seps.end());
                            curLine.insert(curLine.end(), word.begin(), word.end());
                            curUsed += sepW + wordW;
                            at = wordEnd;
                            if (at == source.size()) flushLine(true);
                            continue;
                        }
                        flushLine(false);
                    }
                    if (!ensureSlot()) { areaFull = true; break; }
                    const float inset = startIndent + endIndent + (curFirstInPara ? firstIndent : 0.0f);
                    const bool keepLeading = curFirstInPara && sepStart == 0 && !seps.empty();
                    float leadW = 0.0f;
                    if (keepLeading) {
                        const auto leadAdv = measureAdvances(seps, 0.0f);
                        leadW = std::accumulate(leadAdv.begin(), leadAdv.end(), 0.0f);
                    }
                    const auto wordAdv = measureAdvances(word, leadW);
                    const float wordW = leadW + std::accumulate(wordAdv.begin(), wordAdv.end(), 0.0f);
                    const auto* rd = rows.get(row);
                    const auto sp = rd->second[span];
                    const float avail = std::max(1.0f, (sp.second - sp.first) - inset);
                    if (wordW > avail + 0.5f) {
                        size_t fitRow = 0, fitSpan = 0;
                        if (rows.firstFit(row, span + 1, wordW, inset, fitRow, fitSpan)) {
                            row = fitRow; span = fitSpan;
                        } else if (shapeRows.firstFit(0, 0, wordW, startIndent + endIndent, fitRow, fitSpan)) {
                            areaFull = true;
                            break;
                        }
                        // rows.firstFit may have grown rows.rows, invalidating rd; re-fetch it.
                        rd = rows.get(row);
                    }
                    const auto chosen = rd->second[span];
                    slotBaseline = rd->first;
                    slotX0 = chosen.first; slotX1 = chosen.second;
                    slotAvail = std::max(1.0f, (slotX1 - slotX0) - inset);
                    if (keepLeading) curLine.insert(curLine.end(), seps.begin(), seps.end());
                    curLine.insert(curLine.end(), word.begin(), word.end());
                    curUsed = wordW;
                    at = wordEnd;
                    if (at == source.size()) flushLine(true);
                }
            }

            for (const AreaLineSlot& sl : paraSlots) {
                const auto& L = sl.glyphs;
                auto advances = measureAdvances(L, 0.0f);
                float wsum = std::accumulate(advances.begin(), advances.end(), 0.0f);
                const float lineFirstIndent = sl.firstInParagraph ? firstIndent : 0.0f;
                int align = std::clamp(ps.align, 0, 6);
                const bool justify = align >= 3;
                const bool justifyLine = justify && (align == 6 || !sl.lastInParagraph);
                if (justify) align = align == 4 && sl.lastInParagraph ? 1 : align == 5 && sl.lastInParagraph ? 2 : 0;
                if (justifyLine && sl.avail > wsum) {
                    const size_t spaces = (size_t)std::count_if(L.begin(), L.end(), [](const TextGlyph& g) { return g.codepoint == ' '; });
                    if (spaces) {
                        const float extra = (sl.avail - wsum) / (float)spaces;
                        for (size_t i = 0; i < L.size(); ++i) if (L[i].codepoint == ' ') advances[i] += extra;
                        wsum += extra * (float)spaces;
                    } else if (align == 0 && ps.align == 6 && L.size() > 1) {
                        const float extra = (sl.avail - wsum) / (float)(L.size() - 1);
                        for (size_t i = 0; i + 1 < L.size(); ++i) advances[i] += extra;
                        wsum += extra * (float)(L.size() - 1);
                    }
                }
                const float slack = std::max(0.0f, sl.avail - wsum);
                const float lineStart = sl.spanX0 + startIndent + lineFirstIndent + (align == 1 ? slack * 0.5f : align == 2 ? slack : 0.0f);
                const size_t emittedLine = layoutOut ? layoutOut->lines.size() : 0;
                if (layoutOut) {
                    layoutOut->lines.push_back({sl.startByte, sl.endByte, sl.paragraph, lineStart, lineStart + wsum, sl.baseline, sl.ascent, sl.descent});
                }
                if (!t.vertical) {
                    std::vector<size_t> visualOrder;
                    std::vector<bool> rtlFlags;
                    const uint8_t baseLvl = sl.paragraph < paraBaseLevel.size() ? paraBaseLevel[sl.paragraph] : 0;
                    bidiLineVisualOrder(L, baseLvl, charBidiLevel, charBidiClass, visualOrder, rtlFlags);
                    float localX = lineStart;
                    const float localY = sl.baseline;
                    extend(t.x + lineStart, t.y + localY - sl.ascent, t.x + lineStart + wsum, t.y + localY + sl.descent);
                    for (size_t vi = 0; vi < visualOrder.size(); ++vi) {
                        const size_t i = visualOrder[vi];
                        const float adv = advances[i];
                        const bool rtl = rtlFlags[i];
                        if (layoutOut) {
                            layoutOut->glyphPos.push_back({localX, localY});
                            layoutOut->clusters.push_back({L[i].byteStart, L[i].byteEnd, emittedLine, localX, adv, rtl});
                        }
                        if (L[i].codepoint == '\t') { localX += adv; continue; }
                        Loaded* glyphFont = loadedForGlyph(L[i]);
                        if (!glyphFont) { localX += adv; continue; }
                        const TextStyle& st = styleForCharacter(styles, L[i].character, fallback);
                        const float hs = std::isfinite(st.horizontalScale) && st.horizontalScale > 0 ? st.horizontalScale : 1.0f;
                        const float vs = std::isfinite(st.verticalScale) && st.verticalScale > 0 ? st.verticalScale : 1.0f;
                        const auto strike = strikeMetrics(*glyphFont);
                        const int drawCp = rtl ? bidiMirror(L[i].codepoint) : L[i].codepoint;
                        const int drawGid = (rtl && drawCp != L[i].codepoint) ? -1 : L[i].glyphId;
                        blit(drawCp, t.x + localX, t.y + localY, &glyphFont->info, scaleForGlyph(L[i]), st.size * L[i].sizeScale, L[i].character, adv,
                             strike.first, strike.second, hs, vs, st.baselineShift * pointsToPixels, false,
                             st.bold, st.italic, st.underline, st.strikethrough,
                             std::numeric_limits<float>::quiet_NaN(), drawGid);
                        localX += adv;
                    }
                } else {
                    const float colX = -sl.baseline;
                    float localY = lineStart;
                    extend(t.x + colX - sl.ascent, t.y + lineStart, t.x + colX + sl.descent, t.y + lineStart + wsum);
                    for (size_t i = 0; i < L.size(); ++i) {
                        const float step = advances[i];
                        if (L[i].codepoint == '\t') { localY += step; continue; }
                        Loaded* glyphFont = loadedForGlyph(L[i]);
                        if (!glyphFont) { localY += step; continue; }
                        const float glyphScale = scaleForGlyph(L[i]);
                        int adv = 0, lsb = 0; stbtt_GetCodepointHMetrics(&glyphFont->info, L[i].codepoint, &adv, &lsb);
                        int fa = 0, fd = 0, fg = 0; stbtt_GetFontVMetrics(&glyphFont->info, &fa, &fd, &fg);
                        const TextStyle& st = styleForCharacter(styles, L[i].character, fallback);
                        const float hs = std::isfinite(st.horizontalScale) && st.horizontalScale > 0 ? st.horizontalScale : 1.0f;
                        const float vs = std::isfinite(st.verticalScale) && st.verticalScale > 0 ? st.verticalScale : 1.0f;
                        const float glyphBaseY = localY + fa * glyphScale * vs;
                        if (layoutOut) layoutOut->glyphPos.push_back({colX, glyphBaseY});
                        const auto strike = strikeMetrics(*glyphFont);
                        blit(L[i].codepoint, t.x + colX - adv * glyphScale * hs * 0.5f, t.y + glyphBaseY, &glyphFont->info, glyphScale,
                             st.size * L[i].sizeScale, L[i].character, step, strike.first, strike.second, hs, vs,
                             st.baselineShift * pointsToPixels, true, st.bold, st.italic, st.underline, st.strikethrough);
                        localY += step;
                    }
                }
                prevBaseline = sl.baseline;
                hasPrevBaseline = true;
            }
            pendingSpace = ps.spaceAfter * pointsToPixels;
        }
        if (minX <= maxX) { box[0] = minX; box[1] = minY; box[2] = maxX; box[3] = maxY; }
        else {
            float pb[4] = {};
            if (AreaShape::pathBounds(t.path, pb)) {
                const float ang = rotation * 0.017453292519943295f, cs = std::cos(ang), sn = std::sin(ang);
                float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
                for (float px : {pb[0], pb[2]}) for (float py : {pb[1], pb[3]}) {
                    const float dx = px * transformX, dy = py * transformY;
                    const float cx = t.x + cs * dx - sn * dy, cy = t.y + sn * dx + cs * dy;
                    bx0 = std::min(bx0, cx); by0 = std::min(by0, cy); bx1 = std::max(bx1, cx); by1 = std::max(by1, cy);
                }
                box[0] = bx0; box[1] = by0; box[2] = bx1; box[3] = by1;
            } else {
                box[0] = t.x; box[1] = t.y; box[2] = t.x + t.size * 0.6f; box[3] = t.y + t.size;
            }
        }
        if (logical[0] > logical[2]) { logical[0] = box[0]; logical[1] = box[1]; logical[2] = box[2]; logical[3] = box[3]; }
        return true;
    }
    struct LineMetrics { float ascent=0, descent=0, step=0; };
    std::vector<LineMetrics> metrics(lines.size());
    std::vector<float> baselines(lines.size());
    std::vector<size_t> lineParagraphs(lines.size(), 0);
    for (size_t li = 0; li < lines.size(); ++li)
        if (!lines[li].empty() && lines[li].front().character < paragraphIndexes.size())
            lineParagraphs[li] = paragraphIndexes[lines[li].front().character];
    float lineTop=t.y;
    for(size_t li=0;li<lines.size();++li){
        if (li > 0 && !lines[li].empty() && !lines[li-1].empty() && lineParagraphs[li] != lineParagraphs[li-1]) {
            const size_t previous = lines[li-1].front().character;
            const size_t current = lines[li].front().character;
            const float after = previous < paragraphStyles.size() ? paragraphStyles[previous].spaceAfter : 0.0f;
            const float before = current < paragraphStyles.size() ? paragraphStyles[current].spaceBefore : 0.0f;
            lineTop += (after + before) * pointsToPixels;
        }
        LineMetrics& m=metrics[li];
        for(const TextGlyph& glyph:lines[li]){
            const TextStyle& style=styleForCharacter(styles,glyph.character,fallback);
            Loaded* loaded=loadedForGlyph(glyph);if(!loaded)continue;
            int fontAsc=0,fontDesc=0,fontGap=0;stbtt_GetFontVMetrics(&loaded->info,&fontAsc,&fontDesc,&fontGap);
            const float glyphScale=scaleForGlyph(glyph);
            const float verticalScale=std::isfinite(style.verticalScale)&&style.verticalScale>0?style.verticalScale:1.0f;
            m.ascent=std::max(m.ascent,fontAsc*glyphScale*verticalScale);
            m.descent=std::max(m.descent,-fontDesc*glyphScale*verticalScale);
            m.step=std::max(m.step,std::max(.5f,style.leading)*style.size*verticalScale);
        }
        if(lines[li].empty()){
            m.ascent=asc*scale;m.descent=-desc*scale;m.step=std::max(.5f,fallback.leading)*fallback.size;
        }
        m.step=std::max(m.step,m.ascent+m.descent);
        baselines[li]=lineTop+m.ascent;
        lineTop+=m.step;
    }
    if (!t.vertical) {
        // each line's width, for centring / right
        for (size_t li = 0; li < lines.size(); ++li) {
            // after PhotoCraft (crates/text/src/layout/lines.rs frame_line): clip lines whose baseline
            // falls below a paragraph box's bottom edge (+0.5 px tolerance, letting descenders hang).
            if (t.boxWidth > 0.0f && t.boxHeight > 0.0f && !pathOn && baselines[li] > t.y + t.boxHeight + 0.5f) break;
            const auto& L = lines[li];
            auto advances=glyphAdvances(L,styles,fallback,t.font,36.0f*(std::isfinite(dpi)&&dpi>0?dpi:72.0f)/72.0f);
            float wsum=std::accumulate(advances.begin(),advances.end(),0.0f);
            const int paragraphAlign = !L.empty() && L.front().character < paragraphStyles.size()
                ? paragraphStyles[L.front().character].align : t.align;
            const size_t character = L.empty() ? 0 : L.front().character;
            const ParagraphStyle paragraph = character < paragraphStyles.size() ? paragraphStyles[character] : ParagraphStyle{};
            const bool firstInParagraph = li == 0 || lineParagraphs[li] != lineParagraphs[li-1];
            const float startIndent = paragraph.startIndent * pointsToPixels;
            const float firstIndent = firstInParagraph ? paragraph.firstIndent * pointsToPixels : 0.0f;
            const float available = std::max(0.0f, t.boxWidth - startIndent -
                paragraph.endIndent * pointsToPixels - firstIndent);
            int align = std::clamp(paragraphAlign, 0, 6);
            const bool finalLine = li + 1 == lines.size() || lineParagraphs[li+1] != lineParagraphs[li];
            const bool justify = align >= 3;
            const bool justifyLine = justify && t.boxWidth > 0 && (align == 6 || !finalLine);
            if (justify) align = align == 4 && finalLine ? 1 : align == 5 && finalLine ? 2 : 0;
            if (justifyLine) {
                const size_t spaces = (size_t)std::count_if(L.begin(), L.end(), [](const TextGlyph& glyph) { return glyph.codepoint == ' '; });
                if (spaces) {
                    const float extra = std::max(0.0f, available - wsum) / spaces;
                    for (size_t i = 0; i < L.size(); ++i) if (L[i].codepoint == ' ') advances[i] += extra;
                    wsum += extra * spaces;
                }
            }
            const float anchorX = t.x + startIndent + firstIndent + (t.boxWidth > 0
                ? (align == 1 ? available * 0.5f : align == 2 ? available : 0.0f)
                : 0.0f);
            float gx = anchorX - (align == 1 ? wsum / 2 : align == 2 ? wsum : 0);
            const float gy = baselines[li];
            extend(gx, gy - metrics[li].ascent, gx + wsum, gy + metrics[li].descent);
            const size_t emittedLine = layoutOut ? layoutOut->lines.size() : 0;
            if (layoutOut) {
                const size_t sb = L.empty() ? (lineParagraphs[li] < paraByteRanges.size() ? paraByteRanges[lineParagraphs[li]].first : 0) : L.front().byteStart;
                const size_t eb = L.empty() ? sb : L.back().byteEnd;
                layoutOut->lines.push_back({sb, eb, lineParagraphs[li], gx, gx + wsum, gy, metrics[li].ascent, metrics[li].descent});
            }
            std::vector<size_t> visualOrder;
            std::vector<bool> rtlFlags;
            const uint8_t baseLvl = lineParagraphs[li] < paraBaseLevel.size() ? paraBaseLevel[lineParagraphs[li]] : 0;
            bidiLineVisualOrder(L, baseLvl, charBidiLevel, charBidiClass, visualOrder, rtlFlags);
            for (size_t vi = 0; vi < visualOrder.size(); ++vi) {
                const size_t i = visualOrder[vi];
                const float adv=advances[i];
                const bool rtl = rtlFlags[i];
                if (layoutOut) {
                    layoutOut->glyphPos.push_back({gx, gy});
                    layoutOut->clusters.push_back({L[i].byteStart, L[i].byteEnd, emittedLine, gx, adv, rtl});
                }
                if(L[i].codepoint=='\t'){gx+=adv;continue;}
                Loaded* glyphFont=loadedForGlyph(L[i]);
                if(!glyphFont){gx+=adv;continue;}
                const TextStyle& style=styleForCharacter(styles,L[i].character,fallback);
                const float horizontalScale=std::isfinite(style.horizontalScale)&&style.horizontalScale>0?style.horizontalScale:1.0f;
                const float verticalScale=std::isfinite(style.verticalScale)&&style.verticalScale>0?style.verticalScale:1.0f;
                const auto strike=strikeMetrics(*glyphFont);
                const int drawCp = rtl ? bidiMirror(L[i].codepoint) : L[i].codepoint;
                const int drawGid = (rtl && drawCp != L[i].codepoint) ? -1 : L[i].glyphId;
                blit(drawCp, gx, gy, &glyphFont->info, scaleForGlyph(L[i]),style.size*L[i].sizeScale,L[i].character,adv,strike.first,strike.second,horizontalScale,verticalScale,
                     style.baselineShift*pointsToPixels,false,style.bold,style.italic,style.underline,style.strikethrough,
                     pathOn ? gx - t.x + adv * 0.5f : std::numeric_limits<float>::quiet_NaN(), drawGid);
                gx += adv;
            }
            // an empty line still takes room in the box
            if (!pathOn) { minX = std::min(minX, t.x); maxY = std::max(maxY, gy - metrics[li].descent); }
        }
    } else {
        // letters top to bottom, each centred on its column; lines right to left from x
        float colX=t.x;
        for (size_t li = 0; li < lines.size(); ++li) {
            const auto& L = lines[li];
            const auto advances=glyphAdvances(L,styles,fallback,t.font,36.0f*(std::isfinite(dpi)&&dpi>0?dpi:72.0f)/72.0f);
            const float total=std::accumulate(advances.begin(),advances.end(),0.0f);
            float gy = t.y - (t.align == 1 ? total / 2 : t.align == 2 ? total : 0) + metrics[li].ascent;
            const float cx = colX;
            extend(cx - metrics[li].step * 0.5f, gy - metrics[li].ascent, cx + metrics[li].step * 0.5f, gy - metrics[li].ascent + total);
            if (layoutOut) {
                const size_t sb = L.empty() ? (lineParagraphs[li] < paraByteRanges.size() ? paraByteRanges[lineParagraphs[li]].first : 0) : L.front().byteStart;
                const size_t eb = L.empty() ? sb : L.back().byteEnd;
                layoutOut->lines.push_back({sb, eb, lineParagraphs[li], gy - metrics[li].ascent, gy - metrics[li].ascent + total, -cx, metrics[li].step * 0.5f, metrics[li].step * 0.5f});
            }
            for (size_t i = 0; i < L.size(); ++i) {
                if (layoutOut) layoutOut->glyphPos.push_back({cx, gy});
                if(L[i].codepoint=='\t'){gy+=advances[i];continue;}
                Loaded* glyphFont=loadedForGlyph(L[i]);if(!glyphFont)continue;
                const float glyphScale=scaleForGlyph(L[i]);int adv=0,lsb=0;stbtt_GetCodepointHMetrics(&glyphFont->info,L[i].codepoint,&adv,&lsb);
                const TextStyle& style=styleForCharacter(styles,L[i].character,fallback);
                const float hs=std::isfinite(style.horizontalScale)&&style.horizontalScale>0?style.horizontalScale:1.0f;
                const float vs=std::isfinite(style.verticalScale)&&style.verticalScale>0?style.verticalScale:1.0f;
                const auto strike=strikeMetrics(*glyphFont);
                const float glyphSize=style.size*L[i].sizeScale,step=glyphSize*vs+style.tracking/1000.0f*glyphSize*hs;
                blit(L[i].codepoint, cx - adv * glyphScale * hs / 2, gy,&glyphFont->info,glyphScale,glyphSize,L[i].character,step,strike.first,strike.second,hs,vs,
                     style.baselineShift*pointsToPixels,true,style.bold,style.italic,style.underline,style.strikethrough);
                gy+=style.size*vs+style.tracking/1000.0f*style.size*hs;
            }
            colX-=metrics[li].step;
        }
    }
    if (minX <= maxX) { box[0] = minX; box[1] = minY; box[2] = maxX; box[3] = maxY; }
    else { box[0] = t.x; box[1] = t.y; box[2] = t.x + t.size * 0.6f; box[3] = t.y + t.size; }
    if (logical[0] > logical[2]) { logical[0] = box[0]; logical[1] = box[1]; logical[2] = box[2]; logical[3] = box[3]; }
    if (rasterize && t.antiAlias != TextAntiAlias::Smooth) {
        for (float& a : cov) {
            if (a <= 0.0f || a >= 1.0f) continue;
            if (t.antiAlias == TextAntiAlias::None) a = a >= 0.5f ? 1.0f : 0.0f;
            else if (t.antiAlias == TextAntiAlias::Sharp) a = std::pow(a, 0.90f);
            else if (t.antiAlias == TextAntiAlias::Crisp) a = std::clamp((a - 0.06f) / 0.88f, 0.0f, 1.0f);
            else if (t.antiAlias == TextAntiAlias::Strong) a = std::pow(a, 0.78f);
        }
    }
    return true;
}

// after PhotoCraft (crates/text/src/layout.rs TextLayout::hit_test_line, caret): visual bidi-aware
// hit testing and caret placement over laid-out clusters and lines.
size_t TextLayoutInfo::hitTestLine(float x, float y) const {
    if (lines.empty()) return 0;
    size_t bestLine = 0;
    float bestDist = std::numeric_limits<float>::max();
    for (size_t i = 0; i < lines.size(); ++i) {
        const auto& l = lines[i];
        float d = 0.0f;
        if (y < l.baseline - l.ascent) d = (l.baseline - l.ascent) - y;
        else if (y > l.baseline + l.descent) d = y - (l.baseline + l.descent);
        if (d < bestDist) { bestDist = d; bestLine = i; }
    }
    float bestX = std::numeric_limits<float>::max();
    size_t bestOff = lines[bestLine].endByte;
    for (const auto& c : clusters) {
        if (c.line != bestLine) continue;
        const float mid = c.x + c.advance * 0.5f;
        const size_t before = c.rtl ? c.endByte : c.startByte;
        const size_t after = c.rtl ? c.startByte : c.endByte;
        const float d = x < mid ? std::fabs(x - c.x) : std::fabs(x - c.x - c.advance);
        const size_t off = x < mid ? before : after;
        if (d < bestX) { bestX = d; bestOff = off; }
    }
    return bestOff;
}
void TextLayoutInfo::caret(size_t offset, float& outX, float& outTop, float& outBottom) const {
    for (const auto& c : clusters) {
        if (c.startByte == offset && c.line < lines.size()) {
            const auto& l = lines[c.line];
            outX = c.rtl ? c.x + c.advance : c.x;
            outTop = l.baseline - l.ascent;
            outBottom = l.baseline + l.descent;
            return;
        }
    }
    if (lines.empty()) { outX = outTop = outBottom = 0.0f; return; }
    size_t li = lines.size() - 1;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (offset >= lines[i].startByte && offset <= lines[i].endByte) { li = i; break; }
    }
    const auto& l = lines[li];
    float x = l.x1;
    for (const auto& c : clusters) {
        if (c.line == li && c.endByte == offset) { x = c.rtl ? c.x : c.x + c.advance; break; }
    }
    outX = x; outTop = l.baseline - l.ascent; outBottom = l.baseline + l.descent;
}
// after PhotoCraft (crates/text/src/layout.rs TextLayout::overflows)
bool TextLayoutInfo::overflows(const std::string& text) const {
    return !text.empty() && (lines.empty() || lines.back().endByte < text.size());
}

bool textLayout(const Text& t, TextLayoutInfo& out, float dpi) {
    std::vector<float> cov;
    float box[4], logical[4];
    return textCoverageFlat(t, 0, 0, cov, box, dpi, logical, &out, false);
}

// Warp Text, after PhotoCraft (crates/text/src/render.rs WarpSink, layout_warp): the text is bent in text space over
// its logical bounds, then the layer's own scale and rotation apply. PhotoCraft bends the glyph outlines; Chimera
// draws glyphs as coverage, so the flat text is drawn once and carried through a fine mesh whose every point goes
// through the warp and then the transform (cells no bigger than StyleWarp::maxSegment, as PhotoCraft splits lines).
bool textCoverage(const Text& t, int w, int h, std::vector<float>& cov, float box[4], float dpi) {
    float logical[4];
    const int style = t.warped() && !t.pathText ? StyleWarp::parse(t.warpStyle) : -1;
    if (style <= StyleWarp::NONE) return textCoverageFlat(t, w, h, cov, box, dpi, logical);
    // the flat text in text space (no scale or rotation): where it is, then drawn into a buffer round it
    Text flat = t;
    flat.scaleX = flat.scaleY = 1; flat.rotation = 0; flat.warpStyle = "warpNone";
    std::vector<float> src;
    float ink[4];
    if (!textCoverageFlat(flat, 1, 1, src, ink, dpi, logical)) return false;
    const double bounds[4] = {logical[0], logical[1], logical[2], logical[3]};
    const StyleWarp::Warp warp = StyleWarp::Warp::make(style, t.warpBend, t.warpHDistort, t.warpVDistort, !t.warpHorizontal, bounds);
    if (!warp.active) return textCoverageFlat(t, w, h, cov, box, dpi, logical);
    const int bx0 = (int)std::floor(std::min(ink[0], logical[0])) - 2, by0 = (int)std::floor(std::min(ink[1], logical[1])) - 2;
    const int bw = std::clamp((int)std::ceil(std::max(ink[2], logical[2])) + 2 - bx0, 1, 16384);
    const int bh = std::clamp((int)std::ceil(std::max(ink[3], logical[3])) + 2 - by0, 1, 16384);
    flat.x -= bx0; flat.y -= by0;
    float inkLocal[4], logicalLocal[4];
    if (!textCoverageFlat(flat, bw, bh, src, inkLocal, dpi, logicalLocal)) return false;

    // the layer's transform about its anchor, as textCoverageFlat applies it per glyph
    const float sx = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
    const float sy = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
    const float angle = (std::isfinite(t.rotation) ? t.rotation : 0.0f) * 0.017453292519943295f, cs = std::cos(angle), sn = std::sin(angle);
    auto place = [&](double x, double y, float& ox, float& oy) {   // text space -> warped -> transformed (canvas)
        double wx, wy; warp.apply(x, y, wx, wy);
        const float dx = ((float)wx - t.x) * sx, dy = ((float)wy - t.y) * sy;
        ox = t.x + cs * dx - sn * dy; oy = t.y + sn * dx + cs * dy;
    };
    const double cell = warp.maxSegment();
    const int nx = std::clamp((int)std::ceil(bw / cell), 8, 160), ny = std::clamp((int)std::ceil(bh / cell), 8, 160);
    std::vector<float> vx((size_t)(nx + 1) * (ny + 1)), vy(vx.size());
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const size_t k = (size_t)j * (nx + 1) + i;
            place(bx0 + (double)bw * i / nx, by0 + (double)bh * j / ny, vx[k], vy[k]);
        }
    cov.assign((size_t)w * h, 0.0f);
    auto sampleSrc = [&](float u, float v) {   // bilinear, the flat buffer's pixel centres at i + 0.5
        u -= 0.5f; v -= 0.5f;
        const int x0 = (int)std::floor(u), y0 = (int)std::floor(v);
        const float fx = u - x0, fy = v - y0;
        auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= bw || y >= bh ? 0.0f : src[(size_t)y * bw + x]; };
        return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
    };
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    // one triangle: canvas corners a, b, c with their flat-buffer positions
    auto triangle = [&](const float* P, const float* U) {
        const float x0 = std::min({P[0], P[2], P[4]}), x1 = std::max({P[0], P[2], P[4]});
        const float y0 = std::min({P[1], P[3], P[5]}), y1 = std::max({P[1], P[3], P[5]});
        const float det = (P[2] - P[0]) * (P[5] - P[1]) - (P[4] - P[0]) * (P[3] - P[1]);
        if (std::fabs(det) < 1e-9f) return;
        for (int py = std::max(0, (int)std::floor(y0)); py < std::min(h, (int)std::ceil(y1) + 1); ++py)
            for (int px = std::max(0, (int)std::floor(x0)); px < std::min(w, (int)std::ceil(x1) + 1); ++px) {
                const float qx = px + 0.5f, qy = py + 0.5f;
                const float l1 = ((qx - P[0]) * (P[5] - P[1]) - (P[4] - P[0]) * (qy - P[1])) / det;
                const float l2 = ((P[2] - P[0]) * (qy - P[1]) - (qx - P[0]) * (P[3] - P[1])) / det;
                const float l0 = 1 - l1 - l2;
                if (l0 < -1e-4f || l1 < -1e-4f || l2 < -1e-4f) continue;
                const float a = sampleSrc(l0 * U[0] + l1 * U[2] + l2 * U[4], l0 * U[1] + l1 * U[3] + l2 * U[5]);
                if (a <= 0) continue;
                float& o = cov[(size_t)py * w + px]; o = std::max(o, std::min(1.0f, a));
            }
    };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const size_t k00 = (size_t)j * (nx + 1) + i, k10 = k00 + 1, k01 = k00 + nx + 1, k11 = k01 + 1;
            const float u0 = (float)bw * i / nx, u1 = (float)bw * (i + 1) / nx, v0 = (float)bh * j / ny, v1 = (float)bh * (j + 1) / ny;
            const float P1[6] = {vx[k00], vy[k00], vx[k10], vy[k10], vx[k11], vy[k11]}, U1[6] = {u0, v0, u1, v0, u1, v1};
            const float P2[6] = {vx[k00], vy[k00], vx[k11], vy[k11], vx[k01], vy[k01]}, U2[6] = {u0, v0, u1, v1, u0, v1};
            triangle(P1, U1); triangle(P2, U2);
            // the box: the warped cells the ink is in
            const float cu = (u0 + u1) * 0.5f - (inkLocal[0]), cv = (v0 + v1) * 0.5f - (inkLocal[1]);
            if (cu >= -cell && cv >= -cell && cu <= inkLocal[2] - inkLocal[0] + cell && cv <= inkLocal[3] - inkLocal[1] + cell)
                for (size_t k : {k00, k10, k01, k11}) { minX = std::min(minX, vx[k]); maxX = std::max(maxX, vx[k]); minY = std::min(minY, vy[k]); maxY = std::max(maxY, vy[k]); }
        }
    if (minX <= maxX) { box[0] = minX; box[1] = minY; box[2] = maxX; box[3] = maxY; }
    else { box[0] = t.x; box[1] = t.y; box[2] = t.x + t.size * 0.6f; box[3] = t.y + t.size; }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs type.edit kernPair): a manual pair value
// starts from the current font kerning, then replaces it so the pair's appearance changes by `by`.
bool textAdjustKerningPair(Text& text,size_t caret,float by){
    if(!std::isfinite(by))return false;
    const auto styles=text.characterStyles();const size_t count=styles.size();
    if(caret==0||caret>=count)return false;
    std::vector<uint32_t> chars;std::vector<size_t> offsets;size_t byte=0;
    while(byte<text.str.size()){size_t len=0;chars.push_back(utf8CodePoint(text.str,byte,len));offsets.push_back(byte);byte+=std::max<size_t>(1,len);}
    if(caret>=chars.size()||chars[caret-1]=='\n'||chars[caret]=='\n')return false;
    const TextStyle& style=styles[caret-1];const TextStyle& nextStyle=styles[caret];
    float current=style.kern;
    if(!style.kerningOff){
        const std::string& font=style.font.empty()?text.font:style.font;
        const std::string& nextFont=nextStyle.font.empty()?text.font:nextStyle.font;
        if(font==nextFont&&style.size==nextStyle.size){
            Loaded* loaded=fontForStyle(style,text.font);
            if(!loaded)return false;
            const float scale=stbtt_ScaleForPixelHeight(&loaded->info,std::max(1.0f,style.size));
            const float metric=stbtt_GetCodepointKernAdvance(&loaded->info,(int)chars[caret-1],(int)chars[caret])*scale;
            current+=metric/std::max(1.0f,style.size)*1000.0f;
        }
    }
    TextStyle updated=style;updated.kerningOff=true;updated.kern=std::clamp(std::round(current)+by,-1000.0f,10000.0f);
    if(updated.kerningOff==style.kerningOff&&updated.kern==style.kern)return false;
    std::vector<TextStyle> changed=styles;changed[caret-1]=updated;
    text.runs.clear();byte=0;
    for(size_t i=0;i<changed.size();++i){
        const size_t end=i+1<offsets.size()?offsets[i+1]:text.str.size();const size_t len=end-byte;
        if(!text.runs.empty()&&text.runs.back().style==changed[i])text.runs.back().bytes+=len;
        else text.runs.push_back({len,changed[i]});
        byte=end;
    }
    text.syncSummary();return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/options_bar.rs apply_kerning): set kerning mode/value.
bool textSetKerning(Text& text, size_t start, size_t end, bool kerningOff, float kern) {
    if (!std::isfinite(kern)) return false;
    const float clamped = std::clamp(kern, -1000.0f, 10000.0f);
    return textMutateStyleRange(text, start, end, [&](TextStyle& st) {
        st.kerningOff = kerningOff;
        st.kern = clamped;
    });
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs SIZE_PRESETS, TRACKING_PRESETS, preset_label):
// the reference application's exact Character panel size, leading and tracking preset lists.
const std::vector<float>& typeSizePresets() {
    static const std::vector<float> kSizes = {
        6.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 14.0f, 16.0f, 18.0f,
        24.0f, 30.0f, 36.0f, 48.0f, 60.0f, 72.0f, 150.0f, 300.0f
    };
    return kSizes;
}
const std::vector<std::vector<float>>& typeTrackingPresets() {
    static const std::vector<std::vector<float>> kTracking = {
        {-100.0f, -75.0f, -50.0f, -25.0f, -10.0f, -5.0f},
        {0.0f},
        {5.0f, 10.0f, 25.0f, 50.0f, 75.0f, 100.0f, 200.0f}
    };
    return kTracking;
}
std::string typePresetLabel(float value, const char* unit) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.2f", value);
    std::string n = buf;
    while (!n.empty() && n.back() == '0') n.pop_back();
    if (!n.empty() && n.back() == '.') n.pop_back();
    if (n == "-0") n = "0";
    if (!unit || !*unit) return n;
    return n + " " + unit;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs ime_offsets): resolve UTF-8
// byte offsets of caret, anchor and preedit in one pass; a preedit past the end is stale.
static size_t imeCharCount(const std::string& s) {
    size_t count = 0, byte = 0;
    while (byte < s.size()) {
        size_t len = 0;
        utf8CodePoint(s, byte, len);
        byte += std::max<size_t>(1, len);
        ++count;
    }
    return count;
}
static size_t imeByteOf(const std::string& s, size_t ch) {
    size_t count = 0, byte = 0;
    while (byte < s.size() && count < ch) {
        size_t len = 0;
        utf8CodePoint(s, byte, len);
        byte += std::max<size_t>(1, len);
        ++count;
    }
    return byte;
}
bool typeImeOffsets(const std::string& text, const TypeImeState& ed, TypeImeOffsets& out) {
    out = {};
    size_t preStart = 0, preEnd = 0;
    if (ed.hasPreedit) {
        if (ed.preeditLen > (std::numeric_limits<size_t>::max)() - ed.preeditStart) return false;
        preStart = ed.preeditStart;
        preEnd = ed.preeditStart + ed.preeditLen;
    }
    const size_t wanted[4] = {ed.caret, ed.anchor, preStart, preEnd};
    constexpr size_t UNSET = (std::numeric_limits<size_t>::max)();
    size_t bytes[4] = {UNSET, UNSET, UNSET, UNSET};
    size_t chars = 0, byte = 0;
    while (byte < text.size()) {
        for (int i = 0; i < 4; ++i) if (bytes[i] == UNSET && wanted[i] == chars) bytes[i] = byte;
        size_t len = 0;
        utf8CodePoint(text, byte, len);
        byte += std::max<size_t>(1, len);
        ++chars;
    }
    for (int i = 0; i < 4; ++i) {
        if (bytes[i] == UNSET) {
            if (i >= 2 && wanted[i] > chars) return false;
            bytes[i] = text.size();
        }
    }
    if (ed.hasPreedit && preEnd > chars) return false;
    out.cursorByte = bytes[0];
    out.anchorByte = bytes[1];
    out.hasPreedit = ed.hasPreedit;
    if (ed.hasPreedit) {
        out.preeditStartByte = bytes[2];
        out.preeditEndByte = bytes[3];
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs ime_preedit_is_current)
bool typeImePreeditIsCurrent(const std::string& text, const TypeImeState& ed, const TypeImeOffsets& off) {
    if (!ed.hasPreedit) return true;
    if (!off.hasPreedit || off.preeditEndByte < off.preeditStartByte || off.preeditEndByte > text.size()) return false;
    return text.compare(off.preeditStartByte, off.preeditEndByte - off.preeditStartByte, ed.preeditText) == 0;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs reconcile_preedit): returns true if stale.
bool typeImeReconcilePreedit(const std::string& text, TypeImeState& ed) {
    if (!ed.hasPreedit) return false;
    TypeImeOffsets off;
    if (typeImeOffsets(text, ed, off) && typeImePreeditIsCurrent(text, ed, off)) return false;
    ed.clearPreedit();
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs ime_update): write preedit text into
// the layer so it lays out and reflows live, replace on every update, and finalise on commit.
bool typeImeUpdate(Text& text, TypeImeState& ed, const std::string& incoming, bool commit) {
    if (ed.hasPreedit && typeImeReconcilePreedit(text.str, ed)) return false;
    const size_t n = imeCharCount(text.str);
    std::string s;
    s.reserve(incoming.size());
    for (size_t i = 0; i < incoming.size(); ++i) {
        if (incoming[i] == '\r') {
            if (i + 1 < incoming.size() && incoming[i + 1] == '\n') ++i;
            s.push_back('\n');
        } else s.push_back(incoming[i]);
    }
    // Empty preedit or commit while nothing is being composed leaves text and selection alone (#1381).
    if (s.empty() && !ed.hasPreedit) return false;
    size_t start = 0, end = 0;
    if (ed.hasPreedit && ed.preeditLen <= n && ed.preeditStart <= n - ed.preeditLen) {
        start = ed.preeditStart;
        end = ed.preeditStart + ed.preeditLen;
    } else {
        const size_t a = std::min(ed.caret, n), b = std::min(ed.anchor, n);
        start = std::min(a, b);
        end = std::max(a, b);
    }
    if (start == end && s.empty()) {
        ed.clearPreedit();
        return false;
    }
    const size_t len = imeCharCount(s);
    const size_t sb = imeByteOf(text.str, start), eb = imeByteOf(text.str, end);
    if (!text.replaceText(sb, eb, s)) return false;
    ed.caret = start + len;
    ed.anchor = ed.caret;
    if (commit || len == 0) {
        ed.clearPreedit();
    } else {
        ed.hasPreedit = true;
        ed.preeditStart = start;
        ed.preeditLen = len;
        ed.preeditText = s;
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs ime_delete_chars, ime_delete_bytes, ime_delete_around)
static bool typeImeDeleteAround(Text& text, TypeImeState& ed, size_t from, size_t start, size_t end, size_t to) {
    if (from >= start && end >= to) return false;
    if (end < to) {
        if (!text.replaceText(imeByteOf(text.str, end), imeByteOf(text.str, to), "")) return false;
    }
    if (from < start) {
        if (!text.replaceText(imeByteOf(text.str, from), imeByteOf(text.str, start), "")) return false;
    }
    const size_t shift = start - from;
    ed.caret = ed.caret > shift ? ed.caret - shift : 0;
    ed.anchor = ed.anchor > shift ? ed.anchor - shift : 0;
    if (ed.hasPreedit) ed.preeditStart = ed.preeditStart > shift ? ed.preeditStart - shift : 0;
    return true;
}
bool typeImeDeleteChars(Text& text, TypeImeState& ed, size_t beforeChars, size_t afterChars) {
    if (ed.hasPreedit && typeImeReconcilePreedit(text.str, ed)) return false;
    const size_t n = imeCharCount(text.str);
    size_t start = 0, end = 0;
    if (ed.hasPreedit) {
        if (ed.preeditLen > n || ed.preeditStart > n - ed.preeditLen) return false;
        start = ed.preeditStart; end = start + ed.preeditLen;
    } else {
        const size_t a = std::min(ed.caret, n), b = std::min(ed.anchor, n);
        start = std::min(a, b); end = std::max(a, b);
    }
    const size_t from = start > beforeChars ? start - beforeChars : 0;
    const size_t to = std::min(n, end + std::min(afterChars, n - end));
    return typeImeDeleteAround(text, ed, from, start, end, to);
}
bool typeImeDeleteBytes(Text& text, TypeImeState& ed, size_t beforeBytes, size_t afterBytes) {
    if (ed.hasPreedit && typeImeReconcilePreedit(text.str, ed)) return false;
    const size_t n = imeCharCount(text.str);
    size_t start = 0, end = 0;
    if (ed.hasPreedit) {
        if (ed.preeditLen > n || ed.preeditStart > n - ed.preeditLen) return false;
        start = ed.preeditStart; end = start + ed.preeditLen;
    } else {
        const size_t a = std::min(ed.caret, n), b = std::min(ed.anchor, n);
        start = std::min(a, b); end = std::max(a, b);
    }
    const size_t startByte = imeByteOf(text.str, start), endByte = imeByteOf(text.str, end);
    const size_t fromByte = startByte > beforeBytes ? startByte - beforeBytes : 0;
    size_t beforeChars = 0, byte = 0;
    while (byte < startByte) {
        size_t len = 0;
        utf8CodePoint(text.str, byte, len);
        const size_t step = std::max<size_t>(1, len);
        if (byte >= fromByte) ++beforeChars;
        byte += step;
    }
    size_t afterChars = 0;
    byte = endByte;
    while (byte < text.str.size()) {
        size_t len = 0;
        utf8CodePoint(text.str, byte, len);
        const size_t step = std::max<size_t>(1, len);
        if (byte - endByte + step <= afterBytes) ++afterChars;
        else break;
        byte += step;
    }
    const size_t from = start > beforeChars ? start - beforeChars : 0;
    const size_t to = std::min(n, end + std::min(afterChars, n - end));
    return typeImeDeleteAround(text, ed, from, start, end, to);
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/layout.rs offset_at, crates/text/src/warp.rs):
// map a document point onto a path-text curve's arc length (handling closed seams and open endpoint clamping)
// and resolve the nearest caret byte offset in the laid-out line.
size_t typePathOffsetAt(const Text& t, float docX, float docY, float dpi) {
    if (!t.pathText || t.path.empty()) return 0;
    TextLayoutInfo layout;
    if (!textLayout(t, layout, dpi) || layout.lines.empty()) return 0;
    const TextPathMetric metric = pathMetric(t);
    if (metric.points.size() < 4 || metric.length <= 0.0f) return 0;
    // Map document point into local text space (undo layer transform around (t.x, t.y)).
    const float sx = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
    const float sy = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
    const float ang = (std::isfinite(t.rotation) ? t.rotation : 0.0f) * 0.017453292519943295f;
    const float cs = std::cos(ang), sn = std::sin(ang);
    const float dx = docX - t.x, dy = docY - t.y;
    const float lx = t.x + (cs * dx + sn * dy) / sx;
    const float ly = t.y + (-sn * dx + cs * dy) / sy;
    // Find nearest point on flattened path polyline and its arc length.
    const size_t n = metric.points.size() / 2;
    const size_t segCount = metric.closed ? n : (n - 1);
    float bestD2 = std::numeric_limits<float>::max();
    float bestS = 0.0f;
    for (size_t i = 0; i < segCount; ++i) {
        const size_t next = metric.closed ? (i + 1) % n : (i + 1);
        const float ax = metric.points[i * 2], ay = metric.points[i * 2 + 1];
        const float bx = metric.points[next * 2], by = metric.points[next * 2 + 1];
        const float vx = bx - ax, vy = by - ay;
        const float l2 = vx * vx + vy * vy;
        const float u = l2 > 1e-12f ? std::clamp(((lx - ax) * vx + (ly - ay) * vy) / l2, 0.0f, 1.0f) : 0.0f;
        const float px = ax + vx * u, py = ay + vy * u;
        const float d2 = (lx - px) * (lx - px) + (ly - py) * (ly - py);
        if (d2 < bestD2) {
            bestD2 = d2;
            const float s0 = metric.cumulative[i];
            const float s1 = (i + 1 < metric.cumulative.size()) ? metric.cumulative[i + 1] : metric.length;
            bestS = s0 + (s1 - s0) * u;
        }
    }
    const auto& ln = layout.lines[0];
    const float relX0 = ln.x0 - t.x, relX1 = ln.x1 - t.x;
    float delta = bestS - t.pathStart;
    if (metric.closed) {
        const float L = metric.length;
        // Choose the periodic representative of (bestS - pathStart) closest to the text interval [relX0, relX1].
        const float mid = (relX0 + relX1) * 0.5f;
        delta = std::fmod(delta - mid, L);
        if (delta > L * 0.5f) delta -= L;
        if (delta < -L * 0.5f) delta += L;
        delta += mid;
    }
    const float queryX = t.x + delta;
    if (queryX <= ln.x0) return ln.startByte;
    if (queryX >= ln.x1) return ln.endByte;
    return layout.hitTestLine(queryX, ln.baseline);
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs effective_range):
// validate path placement start/end safeguards against NaN/Inf, negative open-path start, and inverted ranges.
bool typePathEffectiveRange(const Text& t, float pathLength, bool closed, float& outStart, float& outEnd) {
    if (!std::isfinite(pathLength) || pathLength <= 0.0f) return false;
    if (!std::isfinite(t.pathStart)) return false;
    const bool hasExplicitEnd = t.pathEnd >= 0.0f || !std::isfinite(t.pathEnd);
    if (hasExplicitEnd && !std::isfinite(t.pathEnd)) return false;
    if (!closed && t.pathStart < 0.0f) return false;
    if (hasExplicitEnd && t.pathEnd < t.pathStart) return false;
    float s = t.pathStart;
    if (closed) {
        s = std::fmod(s, pathLength);
        if (s < 0.0f) s += pathLength;
    } else {
        s = std::clamp(s, 0.0f, pathLength);
    }
    float e = hasExplicitEnd ? (s + (t.pathEnd - t.pathStart)) : (closed ? (s + pathLength) : pathLength);
    if (closed) e = std::min(e, s + pathLength);
    else e = std::clamp(e, s, pathLength);
    outStart = s;
    outEnd = e;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs): crossing the path flips travel
// direction and remaps [start, end] symmetrically onto the opposite side of the curve.
bool typePathFlipRemap(float start, float end, float pathLength, bool closed, float& outStart, float& outEnd) {
    if (!std::isfinite(start) || !std::isfinite(end) || !std::isfinite(pathLength) || pathLength <= 0.0f || end < start) return false;
    const float span = std::min(end - start, pathLength);
    float ns = pathLength - (start + span);
    if (closed) {
        ns = std::fmod(ns, pathLength);
        if (ns < 0.0f) ns += pathLength;
        outStart = ns;
        outEnd = ns + span;
    } else {
        outStart = std::clamp(ns, 0.0f, pathLength);
        outEnd = std::clamp(outStart + span, outStart, pathLength);
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_transform.rs frame, border_points, MOVE_REACH_PT):
// logical text-space bounds (box, area path bounds, or point layout with >=1px guard) mapped by layer transform.
bool typeTransformFrameQuad(const Text& t, float outQuad[8], float dpi) {
    const float sx = std::clamp(std::isfinite(t.scaleX) ? t.scaleX : 1.0f, 0.01f, 100.0f);
    const float sy = std::clamp(std::isfinite(t.scaleY) ? t.scaleY : 1.0f, 0.01f, 100.0f);
    const float ang = (std::isfinite(t.rotation) ? t.rotation : 0.0f) * 0.017453292519943295f;
    const float cs = std::cos(ang), sn = std::sin(ang);
    float r[4] = {};
    if (t.boxWidth > 0.0f && t.boxHeight > 0.0f) {
        r[0] = t.x; r[1] = t.y; r[2] = t.x + t.boxWidth; r[3] = t.y + t.boxHeight;
    } else if (t.areaText && AreaShape::pathBounds(t.path, r)) {
        r[0] += t.x; r[1] += t.y; r[2] += t.x; r[3] += t.y;
    } else {
        TextLayoutInfo layout;
        if (textLayout(t, layout, dpi) && !layout.lines.empty()) {
            r[0] = r[1] = 1e9f; r[2] = r[3] = -1e9f;
            for (const auto& ln : layout.lines) {
                r[0] = std::min(r[0], ln.x0); r[2] = std::max(r[2], ln.x1);
                r[1] = std::min(r[1], ln.baseline - ln.ascent); r[3] = std::max(r[3], ln.baseline + ln.descent);
            }
        } else {
            r[0] = t.x; r[1] = t.y; r[2] = t.x + 1.0f; r[3] = t.y + std::max(1.0f, t.size);
        }
        r[2] = std::max(r[2], r[0] + 1.0f);
        r[3] = std::max(r[3], r[1] + 1.0f);
    }
    for (int i = 0; i < 4; ++i) if (!std::isfinite(r[i])) return false;
    const float pts[4][2] = {{r[0], r[1]}, {r[2], r[1]}, {r[2], r[3]}, {r[0], r[3]}};
    for (int i = 0; i < 4; ++i) {
        const float dx = (pts[i][0] - t.x) * sx, dy = (pts[i][1] - t.y) * sy;
        outQuad[i * 2] = t.x + cs * dx - sn * dy;
        outQuad[i * 2 + 1] = t.y + sn * dx + cs * dy;
    }
    return true;
}
bool typeMoveWithinReach(const Text& t, float docX, float docY, float zoom, float dpi) {
    constexpr float MOVE_REACH_PT = 38.0f;
    float q[8] = {};
    if (!typeTransformFrameQuad(t, q, dpi)) return false;
    const float z = std::max(0.01f, std::isfinite(zoom) ? zoom : 1.0f);
    float minDist = std::numeric_limits<float>::max();
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        const float ax = q[i * 2], ay = q[i * 2 + 1], bx = q[j * 2], by = q[j * 2 + 1];
        const float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
        const float u = l2 > 1e-12f ? std::clamp(((docX - ax) * vx + (docY - ay) * vy) / l2, 0.0f, 1.0f) : 0.0f;
        const float d = std::hypot(docX - (ax + vx * u), docY - (ay + vy * u)) * z;
        minDist = std::min(minDist, d);
    }
    return minDist <= MOVE_REACH_PT;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ctrl_period_cancel_tests.rs):
// Esc or Cmd/Ctrl+. (without Shift/Alt) cancels a Type session unless an IME composition is active.
bool typeCancelShortcut(bool isEscape, bool isPeriod, bool command, bool shift, bool alt, bool imeComposing) {
    if (imeComposing) return false;
    if (isEscape) return true;
    return isPeriod && command && !shift && !alt;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs moved_open_range):
// keep the aligned anchor inside [0, length] when body-dragging an open path text interval.
float typePathMovedOpenRange(float start, float end, float delta, float align, float length, float& outEnd) {
    const float span = end - start;
    const float anchor = std::clamp(start + span * align + delta, 0.0f, length);
    if (align <= 0.0f) { outEnd = std::min(anchor + span, length); return anchor; }
    if (align >= 1.0f) { outEnd = anchor; return std::max(anchor - span, 0.0f); }
    const float half = std::min({span * 0.5f, anchor, length - anchor});
    outEnd = anchor + half;
    return anchor - half;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs resize_box, handle_sides, MIN_BOX = 4.0):
// recompute the paragraph box from its press-time snapshot; Alt mirrors the opposite edge about the press centre
// and clamps at MIN_BOX / 2 from that centre so dragging past the centre never inverts or expands the box.
void typeResizeBox(float bx, float by, float w, float h, int handle, float px, float py, bool alt, float outRect[4]) {
    constexpr float MIN_BOX = 4.0f;
    const bool l = handle == 0 || handle == 3 || handle == 7;
    const bool r = handle == 1 || handle == 2 || handle == 5;
    const bool t = handle == 0 || handle == 1 || handle == 4;
    const bool b = handle == 2 || handle == 3 || handle == 6;
    float x0 = bx, y0 = by, x1 = bx + w, y1 = by + h;
    const float cx = bx + w * 0.5f, cy = by + h * 0.5f;
    if (l) x0 = std::min(px, x1 - MIN_BOX);
    if (r) x1 = std::max(px, x0 + MIN_BOX);
    if (t) y0 = std::min(py, y1 - MIN_BOX);
    if (b) y1 = std::max(py, y0 + MIN_BOX);
    if (alt) {
        if (l) { x0 = std::min(px, cx - MIN_BOX * 0.5f); x1 = 2.0f * cx - x0; }
        if (r) { x1 = std::max(px, cx + MIN_BOX * 0.5f); x0 = 2.0f * cx - x1; }
        if (t) { y0 = std::min(py, cy - MIN_BOX * 0.5f); y1 = 2.0f * cy - y0; }
        if (b) { y1 = std::max(py, cy + MIN_BOX * 0.5f); y0 = 2.0f * cy - y1; }
    }
    outRect[0] = x0; outRect[1] = y0; outRect[2] = x1 - x0; outRect[3] = y1 - y0;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs box_handle_at, overlay.rs OVERFLOW_HANDLE = 11.0):
// ordinary 6-px reach on all 8 handles first so middle handles on short boxes keep priority;
// only then the enlarged overflow handle at corner 2 (half-diagonal reach for rotated views).
int typeBoxHandleHit(const Text& t, float cx, float cy, float zoom, bool overflows) {
    if (t.boxWidth <= 0.0f || t.boxHeight <= 0.0f) return -1;
    const float mx = t.x + t.boxWidth * 0.5f, my = t.y + t.boxHeight * 0.5f;
    const float p[16] = {t.x, t.y, t.x + t.boxWidth, t.y, t.x + t.boxWidth, t.y + t.boxHeight, t.x, t.y + t.boxHeight,
                         mx, t.y, t.x + t.boxWidth, my, mx, t.y + t.boxHeight, t.x, my};
    const float z = std::max(zoom, 0.01f);
    const float reach = 6.0f / z;
    const float angle = t.rotation * 0.017453292519943295f, cs = std::cos(angle), sn = std::sin(angle);
    auto at = [&](int i, float tol) {
        const float dx = (p[i * 2] - t.x) * t.scaleX, dy = (p[i * 2 + 1] - t.y) * t.scaleY;
        const float x = t.x + cs * dx - sn * dy, y = t.y + sn * dx + cs * dy;
        return std::fabs(cx - x) <= tol && std::fabs(cy - y) <= tol;
    };
    for (int i = 0; i < 8; ++i) if (at(i, reach)) return i;
    if (overflows) {
        constexpr float OVERFLOW_HANDLE = 11.0f;
        const float big = OVERFLOW_HANDLE * 0.5f * 1.41421356237f / z;
        if (at(2, big)) return 2;
    }
    return -1;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/mask_escape_tests.rs):
// Escape commits a non-empty Type Mask regardless of useEscToCommit; empty mask or active IME cancels.
// Returns 0 = ignore, 1 = commit, 2 = cancel.
int typeEscapeAction(bool isMask, bool maskEmpty, bool useEscToCommit, bool imeComposing) {
    if (isMask) return (imeComposing || maskEmpty) ? 2 : 1;
    if (imeComposing) return 0;
    return useEscToCommit ? 1 : 2;
}
