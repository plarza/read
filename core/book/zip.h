// A zip, read in place: the file is mapped, and what is in it unpacked only when asked for. One cut short, or without its
// directory, is read as far as it goes. Our own inflate.
#pragma once
#include "../read.h"

typedef struct ReadZip ReadZip;                                // counted
typedef struct { AzaStr path; uint64_t size, packed; uint32_t crc; } ReadZipEntry;
const ReadZip *read_zip_open(const char *path, AzaError *error);
const ReadZipEntry *read_zip_find(const ReadZip *zip, AzaStr path);        // exactly, else whatever its case; or NULL
int32_t read_zip_entries(const ReadZip *zip, const ReadZipEntry **out);
// all of it, or its first `most` bytes. False: what came before the damage is in `out`
bool read_zip_file(const ReadZip *zip, AzaStr path, size_t most, AzaBuf *out, AzaError *error);
bool read_zip_salvaged(const ReadZip *zip);                    // some of the file is missing
// Unpacks raw deflate until `most` bytes, its end, or damage (false: what came before it is in `out`).
bool read_inflate(AzaStr packed, size_t most, AzaBuf *out);
