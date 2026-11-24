"""Drive the Android voice dialog with modeled G2 audio and a local transcription fixture."""
from array import array
from contextlib import contextmanager
from email.parser import BytesParser
from email.policy import default
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import sys
from threading import Thread
import time
import wave

from android_input_check import (
    encode_lc3_tone, first_stereo_frames, microphone_sample, send_watch_message,
    tap_android_control, wait_for_display_text,
)


@contextmanager
def transcription_fixture():
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format, *args):
            pass

        def reply(self, status, value):
            payload = json.dumps(value).encode()
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

        def do_GET(self):
            if self.path != "/v1/models":
                self.reply(404, {})
                return
            self.server.model_requested = True
            self.reply(200, {"data": [{"id": "faceclaw-lab"}]})

        def do_POST(self):
            size = int(self.headers.get("Content-Length", "0"))
            if self.path != "/v1/audio/transcriptions" or not 0 < size <= 1_000_000:
                self.reply(400, {})
                return
            content_type = self.headers.get("Content-Type", "")
            message = BytesParser(policy=default).parsebytes(
                f"Content-Type: {content_type}\r\n\r\n".encode() + self.rfile.read(size))
            try:
                upload, = (part.get_payload(decode=True) for part in message.iter_parts()
                           if part.get_param("name", header="content-disposition") == "file")
                with wave.open(io.BytesIO(upload), "rb") as audio:
                    shape = audio.getnchannels(), audio.getsampwidth(), audio.getframerate()
                    samples = array("h")
                    samples.frombytes(audio.readframes(audio.getnframes()))
                if sys.byteorder != "little":
                    samples.byteswap()
                peak = max(map(abs, samples), default=0)
                if shape != (1, 2, 16_000) or len(samples) < 800 or peak < 1000:
                    raise ValueError("Expected non-silent mono PCM16 from the G2")
            except (ValueError, wave.Error, EOFError) as error:
                self.server.upload_error = str(error)
                self.reply(422, {"error": str(error)})
                return
            self.server.wav = dict(channels=1, sample_rate_hz=16000, samples=len(samples), peak=peak)
            self.reply(200, {"text": "21 + 23"})

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.model_requested = False
        server.upload_error = None
        server.wav = None
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield server
        finally:
            server.shutdown()
            thread.join()


def exercise(adb, radio, get_log, app_log, wait_for, server):
    send_watch_message(adb, app_log, wait_for, "watch-calculator", 4)
    initial = first_stereo_frames(radio, wait_for)
    offset = len(app_log())
    tap_android_control(adb, wait_for, "phone voice button", lambda node: node.get("content-desc") == "Voice input")
    wait_for("stock mic enable through the phone voice button",
             lambda: "Got ACK for G2 mic enable" in app_log()[offset:])
    wait_for("model discovery at the local transcription fixture", lambda: server.model_requested)

    payload = encode_lc3_tone().hex()
    for _ in range(14):
        microphone_sample(radio, get_log, wait_for, "right", payload, "LC3")

    def temple_tap():
        marker = "standalone sys input type=0 source=1"
        offset = len(app_log())
        target = radio / "input-sample-right"
        pending = target.with_suffix(".tmp")
        pending.write_text("40100\n")
        pending.replace(target)
        wait_for("right temple tap to arrive at the Android input handler",
                 lambda: marker in app_log()[offset:])

    offset = len(app_log())
    temple_tap()
    wait_for("mixed microphone disable after the temple tap",
             lambda: "Got ACK for G2 mic disable" in app_log()[offset:])

    def captured_wav():
        if server.upload_error:
            raise SystemExit(f"Android sent an invalid transcription request: {server.upload_error}")
        return server.wav

    wav = wait_for("non-silent WAV from the Android voice dialog", captured_wav)
    transcript = wait_for_display_text(radio, wait_for, initial, "21+23")
    # Stop's final render enables the selected Type Into App action.
    time.sleep(0.75)
    temple_tap()
    answer = wait_for_display_text(radio, wait_for, transcript, "21+23", "44")
    frames = {}
    for stage, captures in (("transcript", transcript), ("answer", answer)):
        frames[stage] = {side: dict(file=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest())
                         for side, path in captures.items()}
    return dict(phone_voice_button=True, stock_g2_capture=True, local_transcription_fixture=True,
                uploaded_wav=wav, transcript="21 + 23", calculator_result="44", frames=frames)
