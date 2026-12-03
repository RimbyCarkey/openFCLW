/* Keep CS asserted on success. Retry only before reading any H4 payload. */
static size_t read_radio_header(size_t capacity)
{
    enum { HEADER_ATTEMPTS = 3 };
    for (unsigned attempt = 0; attempt < HEADER_ATTEMPTS && (READY & RADIO_PIN); ++attempt) {
        MMIO(0x40010468) = RADIO_PIN;
        const uint32_t header = exchange_header(0x81);
        const size_t count = header >> 8;
#ifdef PHYSICAL_READY_TRACE
        const uint8_t status = (uint8_t)header;
        ready_trace_host(status == 0xc0 ? READY_SPI_HEADER : READY_SPI_BAD_HEADER,
                         status == 0xc0 ? (uint8_t)count : status, ready_trace_state());
#endif
#ifdef PHYSICAL_HCI_READ_TRACE
        hci_read_header(header, count);
#endif
        const bool valid = (header & 255u) == 0xc0 && count && count <= capacity;
        if (valid && (READY & RADIO_PIN)) return count;
        MMIO(0x4001044c) = RADIO_PIN;
        /* A valid header followed by lost READY is retried on a later poll. */
        if (valid) break;
    }
    return 0;
}
