"""Creates the Vitis platform and builds the SynthSlate 1.1.2 application.

Run with the Vitis 2024.2 CLI:
    vitis -s vitis/scripts/create_vitis_ws.py

The script reads the XSA from vitis/hw and imports the sources from vitis/src.
SYNTHSLATE_VITIS_WS selects the workspace destination.
"""

import os
from pathlib import Path
import xml.etree.ElementTree as ET
from zipfile import BadZipFile, ZipFile

import vitis

PLATFORM_NAME = "SynthSlate_Platform_v1_1"
APP_NAME = "SynthSlate_App_v1_1"
XSA_NAME = "SynthSlate_v1_1.xsa"
CPU = "ps7_cortexa9_0"
DOMAIN = "standalone_ps7_cortexa9_0"
LINK_SOURCES = False

XILFFS_CONFIG = {
    "XILFFS_enable_multi_partition": "true",
    "XILFFS_num_logical_vol": "3",
}

class WorkspaceError(Exception):
    """Reports workspace setup or build-output errors."""
    pass

def log(message):
    """Prints build progress immediately to the terminal."""
    print(message, flush=True)

def repo_vitis_dir():
    """Locates the repository's vitis directory from the script path or current directory."""
    if "__file__" in globals():
        return Path(__file__).resolve().parent.parent
    cwd = Path.cwd()
    if (cwd / "vitis" / "scripts" / "create_vitis_ws.py").is_file():
        return cwd / "vitis"
    return cwd

def validate_xsa(path):
    """Reads the hardware handoff and checks the bitstream and required display/audio ports."""
    export_hint = "Generate the v1.1 bitstream, then use write_hw_platform -fixed -include_bit."
    try:
        with ZipFile(path) as archive:
            handoff = next((name for name in archive.namelist()
                            if Path(name).name == "design_1.hwh"), None)
            if handoff is None:
                raise WorkspaceError(f"No design_1 hardware handoff in {path}.\n{export_hint}")
            if not any(item.filename.lower().endswith(".bit") and item.file_size > 0
                       for item in archive.infolist()):
                raise WorkspaceError(f"No bitstream included in {path}.\n{export_hint}")
            design = ET.fromstring(archive.read(handoff))
    except (BadZipFile, OSError, ET.ParseError) as exc:
        raise WorkspaceError(f"Can't read the hardware export {path}:\n{exc}") from exc

    ports = {port.get("NAME") for port in design.findall("./EXTERNALPORTS/PORT")}
    if not {"ck_io40_RST", "ck_io34_TOUCH_IRQ"} <= ports:
        raise WorkspaceError(
            f"{path} lacks the daughterboard LCD reset or touch IRQ port.\n{export_hint}"
        )
    modules = {module.get("INSTANCE"): module for module in design.findall(".//MODULE")}
    module = modules.get("synth_audio_core_0")
    expected = {"i_table_word", "i_midi_word", "o_table_status", "o_audio_sample"}
    actual = set() if module is None else {
        port.get("NAME") for port in module.findall("./PORTS/PORT")
    }
    if not expected <= actual:
        raise WorkspaceError(f"{path} lacks the v1.1 shared audio core.\n{export_hint}")

def find_xsa(vitis_dir):
    """Selects the configured hardware export and returns its validated absolute path."""
    override = os.environ.get("SYNTHSLATE_VITIS_XSA")
    if override:
        candidates = [Path(override).expanduser()]
    else:
        candidates = [
            vitis_dir / "hw" / XSA_NAME,
            vitis_dir.parent / "fpga" / "SynthSlate_v1_1" / XSA_NAME,
        ]
    for candidate in candidates:
        if candidate.is_file():
            path = candidate.resolve()
            validate_xsa(path)
            return path
    searched = "\n  ".join(str(path) for path in candidates)
    raise WorkspaceError(f"Export the v1.1 XSA before running this script. Searched:\n  {searched}")

def find_xilffs():
    """Finds the XilFFS filesystem service in the Vitis installation."""
    roots = []
    if os.environ.get("XILINX_VITIS"):
        roots.append(Path(os.environ["XILINX_VITIS"]))
    roots.append(Path("C:/Xilinx/Vitis/2024.2"))
    for root in roots:
        services = root / "data" / "embeddedsw" / "lib" / "sw_services"
        libraries = sorted(path for path in services.glob("xilffs_v*") if path.is_dir())
        if libraries:
            return libraries[-1].resolve()
    raise WorkspaceError("Could not find the installed xilffs library. Set XILINX_VITIS.")

def nonempty_file(path):
    """Reports whether the path identifies a file containing data."""
    return path.is_file() and path.stat().st_size > 0

def find_app_elf(app_dir):
    """Finds the named application ELF beneath its generated component directory."""
    return next((path for path in app_dir.rglob(APP_NAME + ".elf") if nonempty_file(path)), None)

def build_platform(client, xsa, xilffs, xpfm):
    """Creates the standalone platform, sets XilFFS partition options and builds its XPFM."""
    log(f"XSA: {xsa}")
    log(f"xilffs: {xilffs}")
    client.create_platform_component(
        name=PLATFORM_NAME,
        hw_design=xsa.as_posix(),
        os="standalone",
        cpu=CPU,
        domain_name=DOMAIN,
    )
    platform = client.get_component(name=PLATFORM_NAME)
    domain = platform.get_domain(name=DOMAIN)
    domain.set_lib(lib_name="xilffs", path=xilffs.as_posix())
    for param, value in XILFFS_CONFIG.items():
        domain.set_config(option="lib", param=param, value=value, lib_name="xilffs")

    log(f"Building platform {PLATFORM_NAME}...")
    try:
        result = platform.build()
    except Exception as exc:
        raise WorkspaceError(
            f"Platform build failed: {exc}\n"
            "Look above for the first platform/BSP build error."
        ) from exc

    if not nonempty_file(xpfm):
        raise WorkspaceError(
            f"Platform build did not export:\n  {xpfm}\n"
            f"platform.build() returned {result!r}.\n"
            "Look above for the first CMake, BSP, or tool error during platform build.\n"
            "If the CLI only printed a generic error, open this workspace in the "
            "Vitis IDE and build the platform there to see its transcript."
        )
    log(f"Platform export: {xpfm}")

def create_workspace():
    """Creates the platform and application, imports source files and builds the ELF."""
    vitis_dir = repo_vitis_dir()
    src_dir = vitis_dir / "src"
    ws_dir = Path(
        os.environ.get("SYNTHSLATE_VITIS_WS") or (vitis_dir / "workspace")
    ).expanduser().resolve()

    entries = sorted(p.name for p in src_dir.iterdir() if not p.name.startswith(".")) \
        if src_dir.is_dir() else []
    if not entries:
        raise WorkspaceError(f"No application sources found in {src_dir}")

    platform_dir = ws_dir / PLATFORM_NAME
    app_dir = ws_dir / APP_NAME
    xpfm = platform_dir / "export" / PLATFORM_NAME / (PLATFORM_NAME + ".xpfm")
    log(f"Workspace: {ws_dir}")

    if platform_dir.exists() or app_dir.exists():
        raise WorkspaceError(
            f"SynthSlate v1.1 components already exist in {ws_dir}.\n"
            "Set SYNTHSLATE_VITIS_WS to a new, short directory for this build. "
            "The existing workspace has been left alone."
        )

    xsa = find_xsa(vitis_dir)
    xilffs = find_xilffs()

    ws_dir.mkdir(parents=True, exist_ok=True)
    client = vitis.create_client()
    try:
        client.set_workspace(path=ws_dir.as_posix())
        build_platform(client, xsa, xilffs, xpfm)

        log(f"Creating application {APP_NAME}...")
        client.create_app_component(name=APP_NAME, platform=xpfm.as_posix(), domain=DOMAIN)
        app = client.get_component(name=APP_NAME)
        extra = {"is_skip_copy_sources": True} if LINK_SOURCES else {}
        app.import_files(
            from_loc=src_dir.as_posix(), files=entries, dest_dir_in_cmp="src", **extra
        )
        app.build()
        elf = find_app_elf(app_dir)
        if elf is None:
            raise WorkspaceError(
                f"Application build did not produce {APP_NAME}.elf. See its build output above."
            )
        log(f"Application built: {elf}")
    finally:
        vitis.dispose()

try:
    create_workspace()
except WorkspaceError as exc:
    raise SystemExit(str(exc)) from None
