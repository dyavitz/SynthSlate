# Creates the SynthSlate_v1_1 project for Vivado 2024.2 and the Cora Z7-07S.
# The script adds the RTL and constraints, creates design_1 and generates its
# VHDL wrapper. Generated files use fpga/<project_name>.
#
# Run from the repository root:
#   vivado -mode batch -source fpga/scripts/create_proj.tcl
#
# For an additional project:
#   vivado -mode batch -source fpga/scripts/create_proj.tcl -tclargs --project_name SynthSlate_v1_1_local
#
# After bitstream generation, the printed export command writes the XSA for Vitis.

namespace eval ::synthslate_project {}

# Collects matching source files recursively and returns their unique paths.
proc ::synthslate_project::collect {dir patterns} {
    set files {}
    foreach pattern $patterns {
        lappend files {*}[glob -nocomplain -directory $dir -types f $pattern]
    }
    foreach subdir [glob -nocomplain -directory $dir -types d *] {
        lappend files {*}[collect $subdir $patterns]
    }
    return [lsort -unique $files]
}

# Checks that the constraint file contains the daughterboard port names.
proc ::synthslate_project::check_xdc {path} {
    if {![file isfile $path]} {
        error "Missing the working daughterboard constraints: $path"
    }
    set fd [open $path r]
    set rc [catch {read $fd} contents options]
    close $fd
    if {$rc} {return -options $options $contents}
    set constraints [regsub -all -line {^\s*#[^\n]*} $contents {}]
    foreach port {
        ck_io34_TOUCH_IRQ ck_io35_TOUCH_MISO ck_io36_TOUCH_CS ck_io37_SCK
        ck_io38_MOSI ck_io39_DC ck_io40_RST ck_io41_CS
    } {
        if {![regexp -- [format {\m%s\M} $port] $constraints]} {
            error "Missing $port in $path. Use SynthSlate.xdc from the working daughterboard snapshot."
        }
    }
}

# Creates the project, adds sources and constraints, builds the block design
# and generates its top-level wrapper. Returns the project path.
proc ::synthslate_project::build {script_dir options} {
    set project_name SynthSlate_v1_1
    while {[llength $options] > 0} {
        set option [lindex $options 0]
        set options [lrange $options 1 end]
        switch -- $option {
            --project_name {
                if {[llength $options] == 0} {error "--project_name needs a value."}
                set project_name [lindex $options 0]
                set options [lrange $options 1 end]
            }
            default {error "Unknown argument '$option'. Use --project_name <name>."}
        }
    }
    if {![regexp {^[A-Za-z][A-Za-z0-9_]*$} $project_name]} {
        error "Use a project name starting with a letter and containing only letters, numbers, and underscores."
    }
    if {![string match {2024.2*} [version -short]]} {
        error "This project uses the SynthSlate Vivado 2024.2 block design. Run it in Vivado 2024.2."
    }
    if {[llength [get_projects -quiet]] > 0} {
        error "Close the open Vivado project before generating the new one."
    }

    set fpga_dir [file dirname $script_dir]
    set src_dir [file join $fpga_dir sources]
    set xdc_file [file join $fpga_dir constraints SynthSlate.xdc]
    set cdc_file [file join $fpga_dir constraints SynthSlate_CDC.tcl]
    set project_dir [file join $fpga_dir $project_name]
    set bd_script [file join $script_dir create_bd.tcl]
    if {![file isdirectory $src_dir]} {error "Missing project folder: $src_dir"}
    if {![file isfile $bd_script]} {error "Put create_bd.tcl beside create_proj.tcl: $bd_script"}
    if {[file exists $project_dir]} {
        error "Project directory already exists: $project_dir. Pick a new --project_name or move the old generated directory."
    }
    check_xdc $xdc_file
    if {![file isfile $cdc_file]} {error "Missing the timing constraints: $cdc_file"}

    set design_srcs [collect $src_dir {*.vhd *.vhdl *.v *.sv *.vh *.svh}]
    set source_names {}
    foreach f $design_srcs {lappend source_names [file tail $f]}
    foreach required {synth_adsr_pkg.vhd synth_midi_pkg.vhd synth_poly_pkg.vhd synth_audio_core.vhd oscillator_voice_bank.vhd ps_midi_note_rx.vhd wavetable_morph_shared.vhd audio_reset_sync.vhd note_to_phase_inc.vhd i2s_audio_out.vhd i2s_transceiver.vhd} {
        set matches [lsearch -all -exact $source_names $required]
        if {[llength $matches] != 1} {
            error "Expected one $required in $src_dir. Restore the v1.1 HDL sources before generating the project."
        }
    }
    create_project $project_name $project_dir -part xc7z007sclg400-1
    set project [current_project]
    set board_part digilentinc.com:cora-z7-07s:part0:1.1
    if {[llength [get_board_parts -quiet $board_part]] > 0} {
        set_property board_part $board_part $project
        set_property platform.board_id cora-z7-07s $project
    } else {
        puts "INFO: Cora board files not found; using the working PS7 configuration and explicit 125 MHz clock input."
    }

    set_property -dict [list \
        default_lib xil_defaultlib \
        enable_vhdl_2008 1 \
        target_language VHDL \
        simulator_language VHDL \
        xpm_libraries {XPM_CDC XPM_FIFO XPM_MEMORY} \
        ip_cache_permissions {read write} \
        mem.enable_memory_map_generation 1 \
        use_inline_hdl_ip 1] $project

    add_files -norecurse -fileset sources_1 $design_srcs
    add_files -norecurse -fileset constrs_1 [list $xdc_file $cdc_file]
    set_property target_constrs_file $xdc_file [get_filesets constrs_1]
    set_property -dict {USED_IN_SYNTHESIS false PROCESSING_ORDER LATE} [get_files $cdc_file]

    update_compile_order -fileset sources_1
    set bd_name [source $bd_script]
    set bd_files [get_files -quiet "${bd_name}.bd"]
    if {$bd_name ne "design_1" || [llength $bd_files] != 1} {
        error "create_bd.tcl did not create design_1.bd."
    }
    set bd_file [lindex $bd_files 0]
    set_property REGISTERED_WITH_MANAGER 1 $bd_file
    set_property SYNTH_CHECKPOINT_MODE Hierarchical $bd_file

    set wrapper [make_wrapper -fileset sources_1 -files $bd_file -top]
    if {![file isfile $wrapper]} {
        if {[llength $wrapper] != 1 || ![file isfile [lindex $wrapper 0]]} {
            error "Could not generate design_1_wrapper."
        }
        set wrapper [lindex $wrapper 0]
    }
    add_files -norecurse -fileset sources_1 [list $wrapper]
    set_property top design_1_wrapper [get_filesets sources_1]
    set_property top_auto_set 0 [get_filesets sources_1]
    update_compile_order -fileset sources_1

    set xpr [file join $project_dir "${project_name}.xpr"]
    set xsa [file join [file dirname $fpga_dir] vitis hw SynthSlate_v1_1.xsa]
    file mkdir [file dirname $xsa]
    puts "INFO: Open $xpr, run implementation, and open the implemented design."
    puts "INFO: After bitstream generation, export from the Vivado Tcl Console:"
    puts "      [list write_hw_platform -fixed -include_bit -force $xsa]"
    return $xpr
}

::synthslate_project::build [file dirname [file normalize [info script]]] \
    [expr {[info exists ::argv] ? $::argv : {}}]
