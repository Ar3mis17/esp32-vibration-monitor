// Streams raw samples over USB serial so tools/record.py can save them as a dataset.
#pragma once
#include "vib.h"

void record_init(void);
void record_push(const vib_sample_t *v, int n); // sends only while the PC keeps asking
void record_gap(void);                          // call when samples were lost
