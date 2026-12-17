#pragma once
#include <regex>
#include <set>
#include <string>
#include <vector>
namespace duckdb { namespace material_v3 {
// Authored aliases: ISO 1629/ASTM D1418 public nomenclature tables and German
// chemical-name surfaces; provenance in material-v3-candidate-grid.md.
inline std::string Aliases(std::string text) {
 static const std::vector<std::pair<std::regex,std::string>> aliases = [] {
  std::vector<std::pair<std::regex,std::string>> out;
  for (const auto &entry : std::vector<std::pair<std::string,std::string>>{{"\\bhydrogenated[\\s-]+nitrile[\\s-]+butadiene[\\s-]+rubber\\b","hnbr"},
{"\\bethylen[\\s-]+propylen[\\s-]+dien[\\s-]+kautschuk\\b","epdm"},
{"\\bethylene[\\s-]+propylene[\\s-]+diene[\\s-]+rubber\\b","epdm"},
{"\\bmethyl[\\s-]+vinyl[\\s-]+silicone[\\s-]+rubber\\b","vmq"},
{"\\bhydrierter[\\s-]+nitrilkautschuk\\b","hnbr"},
{"\\bnitrile[\\s-]+butadiene[\\s-]+rubber\\b","nbr"},
{"\\bfluorosilicone[\\s-]+rubber\\b","fvmq"},
{"\\bfluorsilikonkautschuk\\b","fvmq"},
{"\\bfluorocarbon[\\s-]+rubber\\b","fkm"},
{"\\bperfluorkautschuk\\b","ffkm"},
{"\\bperfluoro[\\s-]+rubber\\b","ffkm"},
{"\\bsilikonkautschuk\\b","vmq"},
{"\\bnitrilkautschuk\\b","nbr"},
{"\\bsilicone[\\s-]+rubber\\b","vmq"},
{"\\bfluorkautschuk\\b","fkm"},
{"\\bsilikon\\b","vmq"},
{"\\bviton\\b","fkm"}})
   out.emplace_back(std::regex(entry.first,std::regex::icase),entry.second);
  return out;
 }();
 for (const auto &entry : aliases) text=std::regex_replace(text,entry.first,entry.second);
 return text;
}
inline std::string Decimal(std::string s) {
 std::replace(s.begin(),s.end(),',','.');
 auto dot=s.find('.'); auto whole=s.substr(0,dot);
 auto first=whole.find_first_not_of('0'); whole=first==std::string::npos?"0":whole.substr(first);
 if(dot==std::string::npos)return whole;
 auto fraction=s.substr(dot+1);while(!fraction.empty() && fraction.back()=='0')fraction.pop_back();
 return whole+(fraction.empty()?"":"."+fraction);
}
// Caller supplies the same NFKC casefold used by the existing matcher.
inline std::string Measures(const std::string &folded) {
 auto text=Aliases(folded);
 static const std::regex lengths(R"(((?:(?:ø|Ø)\s*\d+(?:[.,]\d+)?|\d+(?:[.,]\d+)?(?:\s*(?:x|×)\s*\d+(?:[.,]\d+)?)+)\s*mm\b)|\b(?:l\s*)?(\d+(?:[.,]\d+)?)\s*mm\b)");
 std::string out;size_t last=0;
 for(std::sregex_iterator it(text.begin(),text.end(),lengths),end;it!=end;++it) {
  auto &m=*it;out+=text.substr(last,m.position()-last);
  out+=m[1].matched?m.str():Decimal(m[2].str())+"mm";last=m.position()+m.length();
 }
 return out+text.substr(last);
}
inline std::set<std::string> Codes(const std::string &original) {
 static const std::regex mask("\\b(?:DN|PN)\\s*\\d+(?:[.,]\\d+)?\\b|\\b(?:L|D|B|H)\\s*\\d+(?:[.,]\\d+)?\\s*(?:mm|cm|m)?\\b|\\b\\d+(?:[.,]\\d+)?(?:\\s*[x\u00d7]\\s*\\d+(?:[.,]\\d+)?)+(?:\\s*mm)?|\\b\\d+(?:[.,]\\d+)?\\s*(?:mm|cm|m)\\b|\\b1\\.\\d{4}\\b|\\b(?:GGG?|C|S)\\d+\\b|\\b\\d+(?:\\s+\\d+/\\d+|/\\d+)?[\"\u2033]",std::regex::icase);
 static const std::regex token(R"([A-Za-z0-9]+(?:-[A-Za-z0-9]+)*)");
 static const std::regex lower("[a-z]"),alpha("[A-Za-z]"),digit("[0-9]"),upper("[A-Z]{5,12}");
 static const std::set<std::string> excluded={"epdm","nbr","hnbr","fkm","ffkm","vmq","fvmq","ptfe","epm","mm","cm","kg","inch"};
 auto text=std::regex_replace(Aliases(original),mask," ");std::set<std::string> out;
 for(std::sregex_iterator it(text.begin(),text.end(),token),end;it!=end;++it) {
  auto t=it->str();bool mixed=t.size()>=3 && t.size()<=24 && std::regex_search(t,alpha) && std::regex_search(t,digit);
  bool letters=std::regex_search(original,lower) && std::regex_match(t,upper);
  for(auto &c:t)if(c>='A'&&c<='Z')c+=32;
  if((mixed||letters)&&!excluded.count(t))out.insert(t);
 }
 return out;
}
inline bool CodeConflict(const std::string &a,const std::string &b) {
 auto left=Codes(a),right=Codes(b);if(left.empty()||right.empty())return false;
 for(auto &t:left)if(right.count(t))return false;
 return true;
}
} }
