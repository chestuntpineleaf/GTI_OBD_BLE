#pragma once
#include <string>
#include <cstdint>
#include <cstddef>
namespace gti {
// Bounded ASCII response, completed only by ELM prompt. No frame/sequence fiction.
class ElmBuffer {
 std::string text_; bool overflow_=false;
public:
 void reset(){text_.clear();overflow_=false;}
 bool push(uint8_t c){if(c=='>')return true;if(text_.size()<2048)text_+=char(c);else overflow_=true;return false;}
 const std::string& text()const{return text_;}
 bool overflow()const{return overflow_;}
};
bool elmValue(const std::string&, uint8_t pid, double&, uint32_t&);
bool elmInitOK(const std::string&, unsigned step);
}
