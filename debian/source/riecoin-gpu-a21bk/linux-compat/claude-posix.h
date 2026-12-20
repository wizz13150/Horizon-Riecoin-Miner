// Claude, RC9 Linux : en-tetes POSIX et OpenSSL inclus d'office (lecture des bandes profondes A16 et leur SHA-256).
// Jamais utilise sous Windows.
#pragma once
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/sha.h>
#include <cerrno>
#include <cstdio>
// fopen_s (MSVC) pour le cache d'empreinte des bandes A16 (fichier .sha256-ok) : meme contrat, 0 si ouvert.
inline int fopen_s(std::FILE** f,const char* name,const char* mode){ *f=std::fopen(name,mode); return *f?0:(errno?errno:1); }
