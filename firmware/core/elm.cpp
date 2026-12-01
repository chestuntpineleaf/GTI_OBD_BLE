#include "elm.hpp"
#include <sstream>
#include <vector>
#include <cctype>
namespace gti {
bool elmInitOK(const std::string& t,unsigned step){
 if(t.find('?')!=std::string::npos||t.find("ERROR")!=std::string::npos)return false;
 return step==0?(t.find("ELM")!=std::string::npos||t.find("OBD")!=std::string::npos):t.find("OK")!=std::string::npos;
}
bool elmValue(const std::string& text,uint8_t pid,double& value,uint32_t& bits){
 // ATH1 ATS1 ATD0 ATCAF1: 11-bit CAN header, ISO-TP single frame length.
 // Reject other ECUs, malformed lines and multiple matching answers.
 std::string input=text;for(char& c:input)if(c=='\r')c='\n';std::istringstream lines(input);std::string line;int matches=0;
 while(std::getline(lines,line)){
  std::string s;for(unsigned char c:line)if(!std::isspace(c))s+=char(std::toupper(c));
  if(s.size()<9||s.substr(0,3)!="7E8")continue;
  std::vector<unsigned> b;bool valid=(s.size()%2)==1;
  for(size_t i=3;valid&&i+1<s.size();i+=2){if(!std::isxdigit(s[i])||!std::isxdigit(s[i+1])){valid=false;break;}b.push_back(std::stoul(s.substr(i,2),nullptr,16));}
  if(!valid||b.size()<4||b[0]>7||b[0]<3||b.size()<b[0]+1||b[1]!=0x41||b[2]!=pid)continue;
  unsigned n=1;
  switch(pid){case 0:case 0x20:case 0x40:n=4;break;case 0x0c:case 0x10:case 0x23:case 0x3c:case 0x42:case 0x43:case 0x44:case 0x5e:n=2;break;}
  if(b[0]!=n+2)continue;
  const double a=b[3],ab=n>=2?256*b[3]+b[4]:0;
  if(pid==0||pid==0x20||pid==0x40)bits=(b[3]<<24)|(b[4]<<16)|(b[5]<<8)|b[6];
  else switch(pid){
   case 5:case 0x0f:case 0x46:case 0x5c:value=a-40;break;
   case 0x0c:value=ab/4;break;case 0x42:value=ab/1000;break;
   case 4:case 0x11:case 0x2e:case 0x45:case 0x49:case 0x4a:case 0x4c:value=a*100/255;break;
   case 6:case 7:value=(a-128)*100/128;break;case 0x0e:value=a/2-64;break;
   case 0x10:value=ab/100;break;case 0x23:value=ab*10;break;
   case 0x3c:value=ab/10-40;break;case 0x43:value=ab*100/255;break;
   case 0x44:value=ab/32768;break;case 0x5e:value=ab/20;break;
   case 0x0b:case 0x0d:case 0x33:value=a;break;default:return false;
  }
  matches++;
 }
 return matches==1;
}
}
