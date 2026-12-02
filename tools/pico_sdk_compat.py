"""Bridge the Proton builder's SDK 2.2 assumptions to Pico SDK 2.3+."""

from pathlib import Path

Import("env")

sdk = env.PioPlatform().get_package_dir("framework-picosdk")
if sdk:
    reset = Path(sdk) / "src" / "rp2_common" / "pico_usb_reset"
    if not env.get("PIOMAINPROG") and (reset / "usb_reset.c").is_file():
        # SDK <= 2.2 supplied these callbacks inside pico_stdio_usb. SDK 2.3
        # moved them into a separate component; its headers and source are needed.
        env.AppendUnique(CPPPATH=[str(reset / "include")])
        env.BuildSources(
            "$BUILD_DIR/PicoSDKpico_usb_reset", str(reset), "+<usb_reset.c>"
        )
    if env.get("PIOMAINPROG"):
        legacy_link = Path(sdk) / "src" / "rp2_common" / "pico_crt0" / "rp2350" / "memmap_default.ld"
        platform_link = Path(sdk) / "src" / "rp2350" / "pico_platform"
        modern_link = platform_link / "memmap_default.ld"
        if not legacy_link.exists() and modern_link.is_file():
            # Match SDK 2.3's split linker scripts. The Proton has no PSRAM.
            generated = Path(env.subst("$BUILD_DIR")) / "generated"
            generated.mkdir(parents=True, exist_ok=True)
            (generated / "pico_psram_region.ld").write_text(
                "PSRAM(rwx) : ORIGIN = 0x11000000, LENGTH = 0\n", encoding="utf-8"
            )
            linker = generated / "wristshot_memmap.ld"
            linker.write_text(
                'INCLUDE "default_locations.ld"\n' + modern_link.read_text(encoding="utf-8"),
                encoding="utf-8",
            )
            env.Replace(LDSCRIPT_PATH=str(linker))
            # BuildProgram has already expanded LDSCRIPT_PATH into LINKFLAGS.
            env.Replace(LINKFLAGS=[
                str(flag).replace(str(legacy_link), str(linker)) for flag in env["LINKFLAGS"]
            ])
            env.AppendUnique(LIBPATH=[
                str(platform_link / "script_include"),
                str(Path(sdk) / "src" / "rp2_common" / "pico_standard_link" / "script_include"),
            ])
        # RP2350 now uses `pad` (without a CRC/seed), as specified by the SDK's
        # boot_stage2/CMakeLists.txt. Update only the obsolete platform action.
        stage2 = Path(sdk) / "src" / "rp2350" / "boot_stage2"
        legacy, modern = stage2 / "pad_checksum", stage2 / "pad"
        if not legacy.exists() and modern.is_file():
            executor = env.File("$BUILD_DIR/boot2.S").get_executor()
            actions = []
            for action in executor.get_action_list():
                command = str(action)
                if str(legacy) in command:
                    command = command.replace(str(legacy), str(modern)).replace("-s 0xffffffff", "")
                    action = env.VerboseAction(command, "Generating RP2350 boot2 $BUILD_DIR/boot2.S")
                actions.append(action)
            executor.set_action_list(actions)
