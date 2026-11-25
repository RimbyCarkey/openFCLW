/* EM9305 transactions on the physical IOM6 bus. */
static uint8_t h4_rx[512];
static size_t h4_used;

enum { ZERO_HANDLE_ALIAS = 0x0eff };
volatile uint32_t physical_connection_event[4];
volatile uint32_t physical_acl_event[3];
static bool alias_active;

static void translate_ingress(uint8_t *packet, size_t length)
{
    size_t offset = 0;
    if (packet[0] == 2 && length >= 5) {
        ++physical_acl_event[0];
        physical_acl_event[1] = u16(packet + 1);
        if (length >= 9) physical_acl_event[2] = u16(packet + 7);
        offset = 1;
    } else if (packet[0] == 4 && length >= 8 && packet[1] == 0x3e
               && (packet[3] == 1 || packet[3] == 0x0a)) {
        ++physical_connection_event[0];
        physical_connection_event[1] = u16(packet + 5);
        physical_connection_event[2] = packet[3];
        physical_connection_event[3] = packet[4] | ((unsigned)packet[7] << 8);
        if (!packet[4] && packet[7] == 1 && u16(packet + 5) == 0) {
            alias_active = true;
            offset = 5;
        }
    } else if (packet[0] == 4 && length >= 7 && (packet[1] == 5 || packet[1] == 8
               || (packet[1] == 0x3e && packet[3] == 5))) {
        offset = 4;
    }
    if (!alias_active || !offset || (u16(packet + offset) & 0x0fffu)) return;
    set_u16(packet + offset, (u16(packet + offset) & 0xf000u) | ZERO_HANDLE_ALIAS);
    if (packet[0] == 4 && packet[1] == 5) alias_active = false;
}

static bool wait_fifo(size_t count)
{
    for (unsigned tries = 0; tries < 50000; ++tries)
        if (((IOM(0x100) >> 16) & 255u) >= count) return true;
    return false;
}

static uint32_t exchange_header(uint8_t opcode)
{
    IOM(0x280) = 4;
    IOM(0x120) = 0x201;
    IOM(0x10c) = opcode;
    return wait_fifo(2) ? IOM(0x108) & 65535u : 0;
}

static size_t packet_size(const uint8_t *bytes, size_t count)
{
    if (!count) return 0;
    if (bytes[0] == 4) return count >= 3 ? 3u + bytes[2] : 0;
    if (bytes[0] == 2) return count >= 5 ? 5u + u16(bytes + 3) : 0;
    return MAX_PACKET + 1u;
}

static size_t read_packet(uint8_t *bytes)
{
    size_t length = packet_size(h4_rx, h4_used);
    if ((!length || length > h4_used) && (READY & RADIO_PIN)) {
        MMIO(0x40010468) = RADIO_PIN;
        uint32_t header = exchange_header(0x81);
        size_t count = header >> 8;
        if ((header & 255u) != 0xc0 || !count || count > sizeof(h4_rx) - h4_used) {
            MMIO(0x4001044c) = RADIO_PIN;
            return 0;
        }
        IOM(0x280) = 0;
        IOM(0x120) = (uint32_t)(count << 8) | 2;
        for (size_t offset = 0; offset < count;) {
            size_t n = count - offset < 4 ? count - offset : 4;
            if (!wait_fifo(n)) {
                MMIO(0x4001044c) = RADIO_PIN;
                h4_used = 0;
                return 0;
            }
            uint32_t word = IOM(0x108);
            for (unsigned i = 0; i < n; ++i)
                h4_rx[h4_used++] = (uint8_t)(word >> (8u * i));
            offset += n;
        }
        MMIO(0x4001044c) = RADIO_PIN;
        length = packet_size(h4_rx, h4_used);
    }
    if (length > MAX_PACKET) {
        h4_used = 0;
        ++transport_report.rejected;
        return 0;
    }
    if (!length || length > h4_used) return 0;
    for (size_t i = 0; i < length; ++i) bytes[i] = h4_rx[i];
    h4_used -= length;
    for (size_t i = 0; i < h4_used; ++i) h4_rx[i] = h4_rx[length + i];
    translate_ingress(bytes, length);
    return length;
}

static size_t write_packet(const uint8_t *bytes, size_t length)
{
    MMIO(0x40010468) = RADIO_PIN;
    uint32_t header = 0;
    for (unsigned tries = 0; tries < 50000 && !(READY & RADIO_PIN); ++tries) {}
    if (READY & RADIO_PIN) header = exchange_header(0x42);
    size_t space = (header & 255u) == 0xc0 ? header >> 8 : 0;
    if (length > space) length = space;
    if (length) {
        IOM(0x120) = (uint32_t)(length << 8) | 1;
        for (size_t offset = 0; offset < length;) {
            size_t n = length - offset < 4 ? length - offset : 4;
            uint32_t word = 0;
            for (unsigned i = 0; i < n; ++i) word |= (uint32_t)bytes[offset++] << (i * 8);
            IOM(0x10c) = word;
            if (!wait_fifo(n)) {
                MMIO(0x4001044c) = RADIO_PIN;
                return 0;
            }
            (void)IOM(0x108);
        }
    }
    MMIO(0x4001044c) = RADIO_PIN;
    return length;
}

bool transport_send(const uint8_t *packet, size_t length)
{
    uint8_t translated[MAX_PACKET];
    size_t offset = 0;
    if (length >= 5 && packet[0] == 2) {
        offset = 1;
    } else if (length >= 6 && packet[0] == 1
               && ((packet[2] == 0x20 && (packet[1] == 0x1a || packet[1] == 0x1b))
                   || (packet[2] == 4 && packet[1] == 6))) {
        offset = 4;
    }
    if (alias_active && offset && (u16(packet + offset) & 0x0fffu) == ZERO_HANDLE_ALIAS) {
        if (length > sizeof(translated)) return false;
        for (size_t i = 0; i < length; ++i) translated[i] = packet[i];
        set_u16(translated + offset, u16(packet + offset) & 0xf000u);
        packet = translated;
    }
    while (length) {
        size_t written = 0;
        for (unsigned retries = 0; retries < 64 && !written; ++retries) {
            written = write_packet(packet, length > TX_CHUNK ? TX_CHUNK : length);
            if (!written) for (volatile unsigned delay = 0; delay < 15000; ++delay) {}
        }
        if (!written) return false;
        packet += written;
        length -= written;
    }
    return true;
}
