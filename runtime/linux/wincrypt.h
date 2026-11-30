/* CryptoAPI subset on Linux: random bytes, MD5 and SHA-1 hashes (nn::crypto in nnmisc.c). */
#ifndef SSBU_LINUX_WINCRYPT_H
#define SSBU_LINUX_WINCRYPT_H
#include "windows.h"
typedef ULONG_PTR HCRYPTPROV, HCRYPTHASH, HCRYPTKEY;
typedef unsigned int ALG_ID;
#define PROV_RSA_FULL 1
#define PROV_RSA_AES 24
#define CRYPT_VERIFYCONTEXT 0xF0000000u
#define CALG_MD5 0x8003u
#define CALG_SHA1 0x8004u
#define CALG_SHA_256 0x800cu
#define HP_HASHVAL 0x2u
#define HP_HASHSIZE 0x4u
BOOL CryptAcquireContextA(HCRYPTPROV *p, LPCSTR container, LPCSTR provider, DWORD type, DWORD flags);
BOOL CryptReleaseContext(HCRYPTPROV p, DWORD flags);
BOOL CryptGenRandom(HCRYPTPROV p, DWORD n, BYTE *buf);
BOOL CryptCreateHash(HCRYPTPROV p, ALG_ID alg, HCRYPTKEY key, DWORD flags, HCRYPTHASH *h);
BOOL CryptHashData(HCRYPTHASH h, const BYTE *data, DWORD n, DWORD flags);
BOOL CryptGetHashParam(HCRYPTHASH h, DWORD param, BYTE *out, DWORD *len, DWORD flags);
BOOL CryptDestroyHash(HCRYPTHASH h);
#endif
