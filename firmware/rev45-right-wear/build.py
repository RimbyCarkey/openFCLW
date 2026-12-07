"""Build the local wear-enable route over the exact installed right Rev 45."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
BASE = 0x438000
HOOK = 0x4cf622
BASELINE_SHA = "0397c0a5b2458998f516f835652505858bea9a961307310627d41be979dbe652"


def build(baseline):
    old = baseline.read_bytes()
    assert sha256(old).hexdigest() == BASELINE_SHA
    offset = HOOK - BASE
    end = BASE + len(old)
    assert end % 4 == 0
    with TemporaryDirectory(prefix="rev45-wear-") as directory:
        out = Path(directory)
        layout = out / "wear.ld"
        layout.write_text(
            f"SECTIONS {{ .hook {HOOK:#x} : {{ *(.hook) }} "
            f".text {end:#x} : {{ *(.text) }} }}\n"
        )
        elf = out / "wear.elf"
        subprocess.run(
            ["clang", "--target=arm-none-eabi", "-mcpu=cortex-m55", "-mthumb",
             "-nostdlib", "-fuse-ld=lld", f"-Wl,-T,{layout}", f"-Wl,-e,{HOOK}",
             HERE / "wear-route.s", "-o", elf],
            check=True,
        )
        subprocess.run(
            ["llvm-objcopy", "--dump-section", f".hook={out/'branch'}",
             "--dump-section", f".text={out/'shim'}", elf],
            check=True,
        )
        branch, shim = (out / "branch").read_bytes(), (out / "shim").read_bytes()
    assert len(branch) == 4 and 0 < len(shim) <= 256
    return old[:offset] + branch + old[offset + 4:] + shim


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    image = build(args.baseline)
    with args.output.open("xb") as output:
        output.write(image)
    print(sha256(image).hexdigest())
