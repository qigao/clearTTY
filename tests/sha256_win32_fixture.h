#ifndef CLEARTTY_SHA256_WIN32_FIXTURE_H
#define CLEARTTY_SHA256_WIN32_FIXTURE_H

#include <windows.h>
#include <bcrypt.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>

enum { GTY_TEST_SHA256_BYTES = 32 };

/* Windows golden fixtures retain their original SHA-256 digest oracle using
 * the OS provider. No production crypto dependency or private hash algorithm.
 * Bounded fixture bytes must fit ULONG; failures never report a valid hash. */
static int gty_test_sha256(const void *data,size_t length,uint8_t digest[GTY_TEST_SHA256_BYTES]) {
    if (data==NULL || digest==NULL || length>ULONG_MAX) return -1;
    BCRYPT_ALG_HANDLE algorithm=NULL;
    NTSTATUS status=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,NULL,0);
    if (status<0) return -1;
    BCRYPT_HASH_HANDLE hash=NULL;
    status=BCryptCreateHash(algorithm,&hash,NULL,0,NULL,0,0);
    if (status>=0) {
        status=BCryptHashData(hash,(PUCHAR)data,(ULONG)length,0);
        if (status>=0) status=BCryptFinishHash(hash,digest,GTY_TEST_SHA256_BYTES,0);
        NTSTATUS retired=BCryptDestroyHash(hash);
        if (status>=0) status=retired;
    }
    NTSTATUS retired=BCryptCloseAlgorithmProvider(algorithm,0);
    if (status>=0) status=retired;
    return status>=0?0:-1;
}
#endif
