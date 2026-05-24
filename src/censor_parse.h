/*
 * censor_parse.h : parser for .censor sidecar files (SRT-style)
 *
 * A .censor file is a sequence of blocks separated by blank lines. Each block:
 *   [optional integer index line]
 *   HH:MM:SS,mmm --> HH:MM:SS,mmm
 *   one or more flag lines: VBL, VBO, AM
 *
 * VBL = video blur (pixelate), VBO = video blackout, AM = audio mute.
 *
 * This file has NO VLC dependencies so it can be unit-tested standalone.
 */
#ifndef CENSOR_PARSE_H
#define CENSOR_PARSE_H

#include <stdint.h>
#include <stddef.h>

#define CENSOR_FLAG_VBL  0x01u   /* video blur / pixelate */
#define CENSOR_FLAG_VBO  0x02u   /* video blackout        */
#define CENSOR_FLAG_AM   0x04u   /* audio mute            */

typedef struct
{
    int64_t  start_us;   /* inclusive, microseconds from media start */
    int64_t  end_us;     /* inclusive */
    unsigned flags;      /* bitwise OR of CENSOR_FLAG_* */
} censor_entry_t;

typedef struct
{
    censor_entry_t *entries;   /* sorted ascending by start_us */
    size_t          count;
} censor_schedule_t;

/* Parse an in-memory buffer. Returns 0 on success (even if 0 entries),
 * negative on hard error (e.g. allocation failure). On success the caller
 * owns sched->entries and must free it with censor_schedule_clear().
 * `out_errors`, if non-NULL, receives the count of skipped malformed blocks. */
int censor_parse_buffer(const char *buf, size_t len,
                        censor_schedule_t *sched, int *out_errors);

/* Convenience: read a file from disk then parse it. Returns 0 on success,
 * -1 if the file cannot be opened, other negative on parse/alloc error. */
int censor_parse_file(const char *path, censor_schedule_t *sched,
                      int *out_errors);

/* Free and zero a schedule. Safe to call on a zeroed struct. */
void censor_schedule_clear(censor_schedule_t *sched);

/* Return the OR of all flags whose [start,end] window (expanded by guard_us
 * on each side) contains time_us. 0 if none. Linear scan is fine for the
 * small schedules these files contain; entries are sorted so we can stop
 * early once start_us - guard_us exceeds time_us. */
unsigned censor_flags_at(const censor_schedule_t *sched,
                         int64_t time_us, int64_t guard_us);

#endif /* CENSOR_PARSE_H */
