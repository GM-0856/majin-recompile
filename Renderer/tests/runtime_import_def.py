import re
import subprocess
import sys
from pathlib import Path


def write_import_definition(readobj: str, runtime: Path, output: Path) -> None:
    result = subprocess.run(
        [readobj, "--sections", "--coff-exports", str(runtime)],
        check=True, capture_output=True, text=True, encoding="utf-8",
    ).stdout
    if "Format: COFF-x86-64" not in result:
        raise ValueError("Expected an x64 Windows runtime")
    sections = []
    for section in re.findall(r"^  Section \{(.*?)^  \}", result, re.M | re.S):
        start = int(re.search(r"VirtualAddress: (0x[0-9A-Fa-f]+)", section)[1], 16)
        size = int(re.search(r"VirtualSize: (0x[0-9A-Fa-f]+)", section)[1], 16)
        sections.append((start, start + size, "IMAGE_SCN_MEM_EXECUTE" in section))
    exports = re.findall(r"  Name: ([^\r\n]+)\r?\n  RVA: (0x[0-9A-Fa-f]+)", result)
    if not sections or not exports:
        raise ValueError("The runtime export table could not be read")
    lines = [f"LIBRARY {runtime.name}", "EXPORTS"]
    for name, address in exports:
        rva = int(address, 16)
        if not rva or not re.fullmatch(r"[A-Za-z0-9_?$@.]+", name):
            continue
        for start, end, executable in sections:
            if start <= rva < end:
                lines.append(f"  {name}" + ("" if executable else " DATA"))
                break
    if len(lines) < 100:
        raise ValueError("Too few named exports in the import definition")
    output.write_text("\n".join(lines) + "\n", encoding="ascii")


if __name__ == "__main__":
    write_import_definition(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
