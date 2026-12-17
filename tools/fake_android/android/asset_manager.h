#pragma once
#include <sys/types.h>
struct AAssetManager; struct AAssetDir; struct AAsset;
enum { AASSET_MODE_STREAMING = 2 };
extern "C" {
AAssetDir* AAssetManager_openDir(AAssetManager*, const char*);
const char* AAssetDir_getNextFileName(AAssetDir*);
void AAssetDir_close(AAssetDir*);
AAsset* AAssetManager_open(AAssetManager*, const char*, int);
off_t AAsset_getLength(AAsset*);
int AAsset_read(AAsset*, void*, size_t);
void AAsset_close(AAsset*);
}
