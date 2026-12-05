"""Build the HSL-TMP H750 firmware with Keil Arm Compiler 6 and CMSIS."""
import argparse
import os
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    subprocess.run([str(arg) for arg in args], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--toolchain",
        type=Path,
        help="Directory with armclang.exe, armlink.exe and fromelf.exe",
    )
    parser.add_argument("--pack-root", type=Path, help="Keil CMSIS pack root")
    args = parser.parse_args()

    candidates = [args.toolchain] if args.toolchain else [
        Path("D:/Keil_v5/ARM/ARMCLANG/bin"),
        Path("C:/Keil_v5/ARM/ARMCLANG/bin"),
    ]
    toolchain = next((p for p in candidates if (p / "armclang.exe").is_file()), None)
    if toolchain is None:
        parser.error("Keil Arm Compiler 6 not found; use --toolchain")

    packs = args.pack_root or Path(os.environ["LOCALAPPDATA"]) / "Arm/Packs"
    cmsis = packs / "ARM/CMSIS/5.9.0/CMSIS/Core/Include"
    if not (cmsis / "cmsis_armclang.h").is_file():
        parser.error(f"CMSIS file not found: {cmsis / 'cmsis_armclang.h'}")

    makefile_path = ROOT / "Makefile"
    if not makefile_path.is_file():
        makefile_path = ROOT / "Makefile.txt"
    makefile = re.sub(r"\\\n", " ", makefile_path.read_text(encoding="utf-8"))
    variables = dict(re.findall(r"(?m)^(\w+)\s*[:?]?=\s*([^\n]*)", makefile))

    def expand(value: str) -> str:
        return re.sub(r"\$\((\w+)\)", lambda m: expand(variables[m[1]]), value)

    sources = expand(variables["C_SOURCES"]).split()
    includes = expand(variables["C_INCLUDES"]).split()
    # CMSIS 5.9.0 has the current cmsis_armclang.h for Arm Compiler 6
    includes = [f"-I{cmsis}", *includes]

    output = ROOT / "build/keil"
    output.mkdir(parents=True, exist_ok=True)
    target = "hsl_tmp_h750"

    run(toolchain / "armclang.exe", "--version")
    cflags = [
        "--target=arm-arm-none-eabi",
        "-mcpu=cortex-m7",
        "-mthumb",
        "-mfpu=fpv5-d16",
        "-mfloat-abi=hard",
        "-Oz",
        "-g",
        "-Wall",
        "-std=gnu11",
        "-ffunction-sections",
        "-fdata-sections",
        "-D__MICROLIB=1",
        "-DUSE_HAL_DRIVER",
        "-DSTM32H750xx",
        *includes,
    ]

    objects = []
    for source in sources:
        obj = output / (Path(source).stem + ".o")
        print(f"Compiling {source}", flush=True)
        run(toolchain / "armclang.exe", *cflags, "-c", source, "-o", obj)
        objects.append(obj)

    startup_src = "startup_stm32h750xx_keil.s"
    startup_obj = output / "startup_stm32h750xx_keil.o"
    print(f"Assembling {startup_src}", flush=True)
    run(
        toolchain / "armclang.exe",
        "--target=arm-arm-none-eabi",
        "-mcpu=cortex-m7",
        "-mthumb",
        "-mfpu=fpv5-d16",
        "-mfloat-abi=hard",
        "-g",
        "-x",
        "assembler-with-cpp",
        "-c",
        startup_src,
        "-o",
        startup_obj,
    )
    objects.append(startup_obj)

    elf = output / f"{target}.elf"
    map_file = output / f"{target}.map"
    print(f"Linking {elf}", flush=True)
    run(
        toolchain / "armlink.exe",
        "--cpu=Cortex-M7",
        "--fpu=FPv5_D16",
        "--library_type=microlib",
        "--scatter=STM32H750VBTx_FLASH.sct",
        "--entry=Reset_Handler",
        "--map",
        f"--list={map_file}",
        "--info=sizes",
        "--info=totals",
        *objects,
        "--output",
        elf,
    )
    run(toolchain / "fromelf.exe", "--i32combined", "--output", output / f"{target}.hex", elf)
    run(toolchain / "fromelf.exe", "--bincombined", "--output", output / f"{target}.bin", elf)
    print(f"Built: {elf}")


if __name__ == "__main__":
    main()
