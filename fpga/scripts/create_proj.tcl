#*****************************************************************************************
# create_proj.tcl : (re)create the SynthSlate Vivado project
#
# Target : Digilent Cora Z7-07S (xc7z007sclg400-1), Vivado 2024.2
# Layout : fpga/sources       custom HDL 
#          fpga/constraints   XDC files
#          fpga/scripts       this script and create_bd.tcl 
#          fpga/<project>     generated project (git-ignored)
#
# Sources and constraints are added BY REFERENCE (add_files -norecurse, no copy), so
# editing them in Vivado edits the files under fpga/sources and fpga/constraints.
#
# Usage (from anywhere):
#   vivado -mode batch -source fpga/scripts/create_proj.tcl
#   vivado -mode batch -source fpga/scripts/create_proj.tcl -tclargs --project_name SynthSlate_v1_1
# or in the Vivado Tcl console:
#   source <repo>/fpga/scripts/create_proj.tcl
#*****************************************************************************************

# ---- user settings ----------------------------------------------------------------------
set proj_name   "SynthSlate_v1_0"
set part        "xc7z007sclg400-1"
set board_part  "digilentinc.com:cora-z7-07s:part0:1.1"
set top_module  "design_1_wrapper"   ;# generated from the block design below
set sim_top     "tb_i2s_transceiver"
set bd_name     "design_1"

# Files that should be in the project but disabled (basename match)
set disabled_files [list]

# Overwrite an existing project folder of the same name? (0 = stop with an error)
set overwrite 0
# -----------------------------------------------------------------------------------------

# Optional command-line overrides
if { $::argc > 0 } {
  for {set i 0} {$i < $::argc} {incr i} {
    set opt [string trim [lindex $::argv $i]]
    switch -- $opt {
      "--project_name" { incr i; set proj_name [lindex $::argv $i] }
      "--overwrite"    { set overwrite 1 }
      default          { puts "WARNING: ignoring unknown option '$opt'" }
    }
  }
}

# Paths derived from this script's location, so the repo can live anywhere
set script_dir [file dirname [file normalize [info script]]]
set fpga_dir   [file dirname $script_dir]
set src_dir    [file join $fpga_dir sources]
set xdc_dir    [file join $fpga_dir constraints]
set proj_dir   [file join $fpga_dir $proj_name]

# Recursively collect files whose names match any of the glob patterns
proc find_files { dir patterns } {
  set found {}
  foreach p $patterns {
    foreach f [glob -nocomplain -directory $dir -types f $p] { lappend found $f }
  }
  foreach d [glob -nocomplain -directory $dir -types d *] {
    set found [concat $found [find_files $d $patterns]]
  }
  return [lsort -unique $found]
}

# Testbench if: named tb_* / *_tb.*, or lives under a 'sim' folder inside sources/
proc is_testbench { f } {
  global src_dir
  set n [string tolower [file tail $f]]
  if { [string match "tb_*" $n] || [string match "*_tb.*" $n] } { return 1 }
  # only look at folders below sources/, not wherever the repo happens to live
  set rel [string range $f [expr {[string length $src_dir] + 1}] end]
  foreach part [lrange [file split [string tolower $rel]] 0 end-1] {
    if { $part eq "sim" } { return 1 }
  }
  return 0
}

# ---- sanity checks ----------------------------------------------------------------------
foreach d [list $src_dir $xdc_dir] {
  if { ![file isdirectory $d] } { error "Missing folder: $d" }
}
set hdl_patterns {*.vhd *.vhdl *.v *.sv *.vh *.svh}
set hdl_files [find_files $src_dir $hdl_patterns]
set xdc_files [find_files $xdc_dir {*.xdc}]
if { [llength $hdl_files] == 0 } { error "No HDL files found under $src_dir" }
if { [llength $xdc_files] == 0 } { puts "WARNING: no .xdc files found under $xdc_dir" }

if { [file exists $proj_dir] } {
  if { $overwrite } {
    puts "INFO: removing existing project folder $proj_dir"
    file delete -force $proj_dir
  } else {
    error "Project folder already exists: $proj_dir  (delete it, or pass --overwrite)"
  }
}

# ---- create project ---------------------------------------------------------------------
create_project $proj_name $proj_dir -part $part

# Board part is optional: it only resolves if Digilent board files are installed
if { [llength [get_board_parts -quiet $board_part]] > 0 } {
  set_property board_part $board_part [current_project]
  set_property platform.board_id "cora-z7-07s" [current_project]
} else {
  puts "WARNING: board part $board_part not installed; continuing with part $part only."
}

set obj [current_project]
set_property -name "default_lib"          -value "xil_defaultlib" -objects $obj
set_property -name "enable_vhdl_2008"     -value "1"              -objects $obj
set_property -name "target_language"      -value "VHDL"           -objects $obj
set_property -name "simulator_language"   -value "VHDL"           -objects $obj
set_property -name "xpm_libraries"        -value "XPM_CDC XPM_FIFO XPM_MEMORY" -objects $obj
set_property -name "ip_cache_permissions" -value "read write"     -objects $obj
set_property -name "mem.enable_memory_map_generation" -value "1"  -objects $obj
set_property -name "use_inline_hdl_ip"    -value "1"              -objects $obj
set_property -name "sim.ip.auto_export_scripts" -value "1"        -objects $obj

# ---- sources_1 / sim_1 (referenced in place, NOT copied) ---------------------------------
set design_srcs {}
set sim_srcs    {}
foreach f $hdl_files {
  if { [is_testbench $f] } { lappend sim_srcs $f } else { lappend design_srcs $f }
}

if { [llength $design_srcs] > 0 } {
  add_files -norecurse -fileset sources_1 $design_srcs
}
foreach f $design_srcs {
  set ext [string tolower [file extension $f]]
  set fo [get_files -of_objects [get_filesets sources_1] $f]
  if { $ext eq ".vhd" || $ext eq ".vhdl" } { set_property file_type VHDL $fo }
  if { [lsearch -exact $disabled_files [file tail $f]] >= 0 } {
    set_property is_enabled 0 $fo
    puts "INFO: disabled $f"
  }
}

if { [llength $sim_srcs] > 0 } {
  add_files -norecurse -fileset sim_1 $sim_srcs
  foreach f $sim_srcs {
    set ext [string tolower [file extension $f]]
    if { $ext eq ".vhd" || $ext eq ".vhdl" } {
      set_property file_type VHDL [get_files -of_objects [get_filesets sim_1] $f]
    }
  }
}

# ---- constraints (referenced in place) --------------------------------------------------
if { [llength $xdc_files] > 0 } {
  add_files -norecurse -fileset constrs_1 $xdc_files
  foreach f $xdc_files {
    set_property file_type XDC [get_files -of_objects [get_filesets constrs_1] $f]
  }
  # New constraints saved from Vivado land in this file
  set target_xdc [lindex $xdc_files 0]
  set_property target_constrs_file $target_xdc [get_filesets constrs_1]
}

# Make sure module-reference sources are known before the block design is built
update_compile_order -fileset sources_1

# ---- block design (scripts/create_bd.tcl, exported with write_bd_tcl) --------------------
# That script reads the open project, so sources must already be added (done above).
set bd_script [file join $script_dir create_bd.tcl]
if { ![file exists $bd_script] } { error "Missing block design script: $bd_script" }
set bd_rc [source $bd_script]
# create_bd.tcl signals failure by returning a non-zero integer (version/IP/module checks)
if { ([string is integer -strict $bd_rc] && $bd_rc != 0) || [llength [get_files -quiet ${bd_name}.bd]] == 0 } {
  error "Block design script failed (return: '$bd_rc'). Check the BD::TCL messages above."
}
catch { close_bd_design [current_bd_design -quiet] }

set bd_file [get_files -norecurse ${bd_name}.bd]
set_property REGISTERED_WITH_MANAGER "1"            $bd_file
set_property SYNTH_CHECKPOINT_MODE   "Hierarchical" $bd_file

set wrapper_path [make_wrapper -fileset sources_1 -files $bd_file -top]
add_files -norecurse -fileset sources_1 $wrapper_path

# ---- tops -------------------------------------------------------------------------------
set_property -name "top"          -value $top_module -objects [get_filesets sources_1]
set_property -name "top_auto_set" -value "0"         -objects [get_filesets sources_1]

if { [llength $sim_srcs] > 0 } {
  catch {
    set_property -name "top"          -value $sim_top -objects [get_filesets sim_1]
    set_property -name "top_lib"      -value "xil_defaultlib" -objects [get_filesets sim_1]
    set_property -name "top_auto_set" -value "0"      -objects [get_filesets sim_1]
  }
}

update_compile_order -fileset sources_1
puts "INFO: Project created: $proj_dir"
puts "INFO: ${proj_name}.xpr  ->  [file join $proj_dir ${proj_name}.xpr]"
