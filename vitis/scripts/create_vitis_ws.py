# create_vitis.py : create the SynthSlate platform + app in the Vitis workspace (Unified IDE, 2024.2)
#
# Layout : vitis/hw/        SynthSlate_v1_0.xsa  (exported from Vivado, committed)
#          vitis/src/       app sources: .c/.cpp/.h, lscript.ld, UserConfig.cmake, Adafruit_GFX/
#          vitis/scripts/   this script
#          vitis/workspace/ generated (git-ignored)
#
# Usage, with the Vitis IDE already open:
#   1. In the IDE: File > Open Workspace > <repo>/vitis/workspace  (create the empty folder in
#      the dialog if it does not exist yet)
#   2. In the IDE's terminal:   vitis -s <repo>/vitis/scripts/create_vitis.py
#
# The script does not launch or switch the IDE; it only fills the workspace folder. If the
# platform already exists in the workspace it does nothing, so nothing is overwritten.
# To rebuild from scratch, remove the platform/app folders (or the whole workspace) first and
# copy out any edits made inside it.
#
# The workspace app gets a COPY of vitis/src. Edit the files in vitis/src and re-create the
# workspace; edits made only inside vitis/workspace are not tracked by git.
#
# Export the XSA from the Vivado Tcl console after the bitstream is built:
#   write_hw_platform -fixed -include_bit -force <repo>/vitis/hw/SynthSlate_v1_0.xsa

import glob
import os
import vitis

# ---- settings ---------------------------------------------------------------------------
PLATFORM_NAME = "SynthSlate_Platform_v1_0"
APP_NAME      = "SynthSlate_App_v1_0"
XSA_NAME      = "SynthSlate_v1_0.xsa"
CPU           = "ps7_cortexa9_0"
DOMAIN        = "standalone_ps7_cortexa9_0"

# xilffs BSP settings (carried over from the original workspace)
XILFFS_CONFIG = {
    "XILFFS_enable_multi_partition": "true",
    "XILFFS_num_logical_vol": "3",
}

# Try linking sources instead of copying (passes is_skip_copy_sources=True to import_files).
# Untested: the AMD docs list the argument but don't describe it. Leave False unless you test it.
LINK_SOURCES = False
# -----------------------------------------------------------------------------------------


def fwd(p):
    return os.path.abspath(p).replace("\\", "/")


try:
    script_dir = os.path.dirname(os.path.abspath(__file__))
except NameError:  # if run in a way that doesn't define __file__, run from the repo root
    script_dir = os.path.join(os.getcwd(), "vitis", "scripts")

vitis_dir = os.path.dirname(script_dir)
repo_dir  = os.path.dirname(vitis_dir)
ws_dir    = fwd(os.path.join(vitis_dir, "workspace"))
src_dir   = fwd(os.path.join(vitis_dir, "src"))


def find_xsa():
    candidates = [
        os.path.join(vitis_dir, "hw", XSA_NAME),                             # committed copy
        os.path.join(repo_dir, "fpga", "SynthSlate_v1_0", XSA_NAME),         # local Vivado build
    ]
    for c in candidates:
        if os.path.isfile(c):
            return fwd(c)
    raise SystemExit("XSA not found. Export it from Vivado to: " + fwd(candidates[0]))


def find_xilffs():
    roots = []
    if os.environ.get("XILINX_VITIS"):
        roots.append(os.environ["XILINX_VITIS"])
    roots.append("C:/Xilinx/Vitis/2024.2")
    for r in roots:
        hits = sorted(glob.glob(os.path.join(r, "data", "embeddedsw", "lib", "sw_services", "xilffs_v*")))
        if hits:
            return fwd(hits[-1])
    raise SystemExit("Could not find the xilffs library under the Vitis install (set XILINX_VITIS).")


def create_workspace():
    if not os.path.isdir(src_dir) or not [e for e in os.listdir(src_dir) if not e.startswith(".")]:
        raise SystemExit("No application sources found in " + src_dir)
    xsa    = find_xsa()
    xilffs = find_xilffs()
    os.makedirs(ws_dir, exist_ok=True)

    # platform
    client = vitis.create_client()
    client.set_workspace(path=ws_dir)

    client.create_platform_component(name=PLATFORM_NAME, hw_design=xsa, os="standalone",
                                     cpu=CPU, domain_name=DOMAIN)
    platform = client.get_component(name=PLATFORM_NAME)
    domain = platform.get_domain(name=DOMAIN)

    domain.set_lib(lib_name="xilffs", path=xilffs)
    for param, value in XILFFS_CONFIG.items():
        domain.set_config(option="lib", param=param, value=value, lib_name="xilffs")

    platform.build()

    # application
    xpfm = fwd(os.path.join(ws_dir, PLATFORM_NAME, "export", PLATFORM_NAME, PLATFORM_NAME + ".xpfm"))
    client.create_app_component(name=APP_NAME, platform=xpfm, domain=DOMAIN)
    app = client.get_component(name=APP_NAME)

    entries = sorted(e for e in os.listdir(src_dir) if not e.startswith("."))
    extra = {"is_skip_copy_sources": True} if LINK_SOURCES else {}
    app.import_files(from_loc=src_dir, files=entries, dest_dir_in_cmp="src", **extra)

    app.build()
    vitis.dispose()   # close this script's connection to the workspace


# ---- main -------------------------------------------------------------------------------
# The IDE may already have put its own files in the workspace folder, so "exists" means the
# platform component is there, not that the folder is non-empty.
platform_dir = os.path.join(ws_dir, PLATFORM_NAME)
app_dir      = os.path.join(ws_dir, APP_NAME)

if os.path.isdir(platform_dir):
    if not os.path.isdir(app_dir):
        print("WARNING: platform exists but the app does not (partial workspace). Remove "
              + fwd(platform_dir) + " and run again to rebuild.")
    else:
        print("Workspace already populated, not rebuilding: " + ws_dir)
else:
    create_workspace()
    print("Workspace created: " + ws_dir)