# Executed in Renode by recovery-restore.py after Blackwall's peer setup.
stream_index = 0
stream_input_sent = False
stream_progress = []


def advance_block(tx):
    global RECOVERY_CURSOR, RECOVERY_FAILURE, peer_stage, stream_index, stream_input_sent
    step = STREAM_BLOCKS[stream_index]
    phase = "output" if stream_input_sent else "request"
    frame = step[phase]
    end = RECOVERY_CURSOR + len(frame)
    if len(tx) < end:
        return
    if tx[RECOVERY_CURSOR:end] != frame:
        RECOVERY_FAILURE = dict(phase=phase, block=stream_index, received=tx[RECOVERY_CURSOR:end])
        peer_stage = "recovery-error"
        return
    RECOVERY_CURSOR = end
    if stream_input_sent:
        queue("block-ack", STREAM_ACK)
        stream_progress.append(step["written"])
        stream_index += 1
    else:
        queue("block-input", step["input"])
    stream_input_sent = not stream_input_sent
