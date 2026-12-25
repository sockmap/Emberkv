# On-disk format, version 1

All integers are little-endian. All checksums are CRC32C.

## Store directory

| File | Purpose |
| --- | --- |
| `LOCK` | Holds the operating system lock. Exclusive for a writer, shared for readers. |
| `MANIFEST` | Ordered list of the segments that make up the store. Replaced atomically. |
| `<16 hex digits>.seg` | A log segment. The last one in the manifest is active, the others are sealed. |

A segment file that the manifest does not list is left over from an interrupted rotation or compaction. The next writer deletes it. Other files in the directory are never touched.

## Manifest

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | `EMBERMAN` |
| 8 | 4 | version |
| 12 | 4 | segment count, *n* |
| 16 | 8 | next segment id |
| 24 | 8 × *n* | segment ids, oldest first |
| 24 + 8*n* | 4 | checksum of everything before it |

It is written to `MANIFEST.tmp`, flushed, then renamed over the old one.

## Segment header, 40 bytes

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | `EMBERSEG` |
| 8 | 4 | version |
| 12 | 4 | checksum of the next 24 bytes |
| 16 | 8 | segment id |
| 24 | 8 | sequence number of the first frame |
| 32 | 8 | random salt |

The header is flushed before the manifest names the segment.

## Frame, 24-byte header plus records

One frame is one atomic write: a single put, a delete, or a whole batch.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `E5 4B 56 1F` |
| 4 | 4 | checksum of the salt, the sequence and the next 16 bytes |
| 8 | 8 | sequence, one higher than the previous frame |
| 16 | 4 | record count |
| 20 | 4 | body size |

A frame with zero records is the close marker. It is appended when a changed store is closed.

## Record, 16-byte header plus data

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | checksum of the salt, the sequence and the rest of the record |
| 4 | 4 | type: 1 put, 2 delete |
| 8 | 4 | key size, 1 to 65535 |
| 12 | 4 | value size, 0 for deletes |
| 16 | | key, then value |

## Opening a store

1. Take the lock and read the manifest.
2. Replay each segment. A frame counts only if its header, its sequence and every record in it are valid.
3. A sealed segment must be valid to its last byte, and the next segment must start at the following sequence number. Anything else is corruption.
4. If the active segment has an invalid frame, search the rest of the file for a later frame of this segment with a higher sequence.
   - None found: this is a torn write. A writer truncates it and flushes. A reader ignores it.
   - Found: a write that came earlier is damaged. Opening fails with `EMBER_CORRUPT` and nothing is changed, unless `EMBER_RECOVER_PREFIX` was requested.

The salt and the sequence keep a value that happens to contain a copy of a log from being mistaken for a real frame.

## Compaction

Live records are copied into new segments with new sequence numbers, the segments are flushed, and one manifest replacement switches over. The old segments are deleted afterwards. A crash at any point leaves either the old set or the new one.
