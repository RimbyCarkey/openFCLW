#include "cfw-record.h"
#include "session-controls.h"
#include "zlib.h"

#define COMPRESSED 4u
#define RESET_CONTEXT 8u
#define START_PACKET 0x80u
#define END_PACKET 0x40u
#define RECORD_HEADER 5u
#define MAX_WIRE 2048u
#define MAX_DECODED 2048u
#define INFLATE_STORAGE __attribute__((section(".inflate"), aligned(8)))

static uint8_t arena[44 * 1024] INFLATE_STORAGE;
static uint8_t record[RECORD_HEADER + MAX_WIRE] INFLATE_STORAGE;
static uint8_t decoded[MAX_DECODED + 1] INFLATE_STORAGE;
static size_t used;
static size_t assembled;
static uint8_t first_sequence;
static uint8_t record_lens;
static uint8_t next_sequence;
static bool assembling;
static bool initialized;
static z_stream stream;

static voidpf allocate(voidpf opaque, uInt count, uInt size)
{
    (void)opaque;
    size_t remaining = sizeof(arena) - used;
    if (!size || count > remaining / size) return 0;
    size_t length = ((size_t)count * size + 7u) & ~(size_t)7u;
    if (length > remaining) return 0;
    uint8_t *result = arena + used;
    used += length;
    return result;
}

static void release(voidpf opaque, voidpf memory)
{
    (void)opaque;
    (void)memory;
}

static uint16_t u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static void reset_context(void)
{
    if (initialized) inflateEnd(&stream);
    initialized = false;
    used = 0;
}

void cfw_record_reset(void)
{
    reset_context();
    assembling = false;
    assembled = 0;
}

static enum RecordResult reject_record(void)
{
    cfw_record_reset();
    return RECORD_REJECTED;
}

static bool decode(size_t length, bool reset, uint16_t *decoded_length)
{
    if (reset) {
        reset_context();
        stream.zalloc = allocate;
        stream.zfree = release;
        stream.opaque = 0;
        initialized = inflateInit(&stream) == Z_OK;
    }
    const uint8_t *input = record + RECORD_HEADER;
    if (!initialized || length < 4 || input[length - 4] || input[length - 3]
        || input[length - 2] != 255 || input[length - 1] != 255) {
        return false;
    }
    stream.next_in = (Bytef *)input;
    stream.avail_in = (uInt)length;
    stream.next_out = decoded;
    stream.avail_out = sizeof(decoded);
    bool valid;
    do {
        uInt input_before = stream.avail_in;
        uInt output_before = stream.avail_out;
        int status = inflate(&stream, Z_BLOCK);
        valid = status == Z_OK && stream.avail_out != 0
            && (stream.avail_in != input_before || stream.avail_out != output_before);
    } while (valid && stream.avail_in != 0);
    /* The final empty stored block must finish at a byte-aligned boundary. */
    valid = valid && stream.data_type == 128;
    *decoded_length = (uint16_t)(sizeof(decoded) - stream.avail_out);
    stream.next_in = 0;
    stream.next_out = 0;
    return valid;
}

enum RecordResult cfw_record_receive(const uint8_t *tpl, size_t length, struct CfwRecord *message)
{
    if (length < 12 || length > 263 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != length - 8 || tpl[4] != 1 || tpl[5] != 1 || tpl[6] != 0xf0
        || tpl[7] != 0 || (tpl[8] & 0x3fu) == 0 || (tpl[8] & 0x3fu) > 2
        || u16(tpl + length - 2) != faceclaw_crc(tpl + 8, length - 10)) {
        return reject_record();
    }
    uint8_t sequence = tpl[2];
    if (tpl[8] & START_PACKET) {
        first_sequence = next_sequence = sequence;
        record_lens = tpl[8] & 3u;
        assembled = 0;
        assembling = true;
    }
    size_t count = length - 11;
    if (!assembling || sequence != next_sequence || (tpl[8] & 3u) != record_lens || count > sizeof(record) - assembled) {
        return reject_record();
    }
    ++next_sequence;
    for (size_t i = 0; i < count; ++i) record[assembled + i] = tpl[9 + i];
    assembled += count;
    if (!(tpl[8] & END_PACKET)) return RECORD_PARTIAL;
    assembling = false;

    if (assembled < RECORD_HEADER || u16(record + 1) != assembled - RECORD_HEADER
        || (record[0] & ~RESET_CONTEXT) != (record_lens | COMPRESSED)) {
        return reject_record();
    }

    uint16_t decoded_length;
    uint16_t checksum = u16(record + 3);
    if (!decode(assembled - RECORD_HEADER, record[0] & RESET_CONTEXT, &decoded_length)
        || !decoded_length || faceclaw_crc(decoded, decoded_length) != checksum) {
        return reject_record();
    }
    message->stream = first_sequence;
    message->lens = record_lens;
    message->length = decoded_length;
    message->checksum = checksum;
    message->body = decoded;
#ifdef FACECLAW_ACK_HISTORY
    message->reset_context = record[0] & RESET_CONTEXT;
#endif
    return RECORD_COMPLETE;
}
