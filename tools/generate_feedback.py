"""Generate WristShot's original three-note shot-complete clip and PCM header."""

import math
from pathlib import Path
import wave


ROOT = Path(__file__).resolve().parents[1]
SAMPLE_RATE = 8000
AMPLITUDE = 24  # Peak PCM offset from the unsigned midpoint (128).
NOTES = ((880.0, 720), (1046.502261, 720), (1318.510228, 1120))


def generate():
    samples = bytearray()
    for frequency, count in NOTES:
        for i in range(count):
            # Smooth note edges without noise, sharp impulses or clipped peaks.
            attack = min(i / 40, 1.0)
            release = min((count - 1 - i) / 240, 1.0)
            envelope = math.sin(math.pi * attack / 2) ** 2
            envelope *= math.sin(math.pi * release / 2) ** 2
            value = AMPLITUDE * envelope * math.sin(2 * math.pi * frequency * i / SAMPLE_RATE)
            samples.append(128 + round(value))

    asset = ROOT / "assets/audio/shot_complete.wav"
    asset.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(asset), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(1)
        output.setframerate(SAMPLE_RATE)
        output.writeframes(samples)

    lines = [
        "#ifndef WRISTSHOT_FEEDBACK_SAMPLES_H",
        "#define WRISTSHOT_FEEDBACK_SAMPLES_H",
        "#include <stdint.h>",
        "",
        "// Original three-note clip. Regenerate with tools/generate_feedback.py.",
        "// Same unsigned 8-bit, 8 kHz PCM as assets/audio/shot_complete.wav.",
        f"#define FEEDBACK_SAMPLE_RATE_HZ {SAMPLE_RATE}u",
        f"#define FEEDBACK_SAMPLE_COUNT {len(samples)}u",
        "static const uint8_t feedback_samples[FEEDBACK_SAMPLE_COUNT] = {",
    ]
    lines.extend("    " + ",".join(str(value) for value in samples[i:i + 24]) + ","
                 for i in range(0, len(samples), 24))
    lines.extend(["};", "", "#endif", ""])
    (ROOT / "include/feedback_samples.h").write_text("\n".join(lines))
    print(f"Generated {len(samples)} samples ({len(samples) / SAMPLE_RATE:.3f} s): {asset.name}")


if __name__ == "__main__":
    generate()
