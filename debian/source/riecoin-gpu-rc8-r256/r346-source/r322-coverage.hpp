#pragma once
#include <cstdlib>
#include <stdexcept>
// Claude : la borne basse de la route dense devient reglable (ASTRA_CLAUDE_DENSE_MIN_BITS, 1024 a 1136).
// Sans la variable, comportement d'origine (1136 ou 1144). Le noyau dense accepte tout module impair de 3 a 1184 bits.
namespace r322 { inline bool extended=true;
inline unsigned claude_floor(){
  static const unsigned value=[]{
    const char* e=std::getenv("ASTRA_CLAUDE_DENSE_MIN_BITS");
    if(!e || !*e)return 0u;
    char* end=nullptr;const unsigned long n=std::strtoul(e,&end,10);
    if(*end || n<1024ul || n>1136ul)throw std::runtime_error("Claude dense minimum bits must be 1024..1136");
    return static_cast<unsigned>(n);}();
  return value;}
inline unsigned minimum_bits(){const unsigned f=claude_floor();return f?f:(extended?1136u:1144u);} }
