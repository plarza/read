// A QR code, made here: each cell 1 for dark, row after row.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { QR_MOST = 177 };
int qr_make(const char *text, size_t length, uint8_t cells[QR_MOST * QR_MOST]);   // how many cells each side has, without the four of white round it; 0: too long, over 2331 bytes
