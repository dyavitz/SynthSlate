# Limits signal delay between the 100 MHz control and 12.288 MHz audio clocks,
# and defines timing exceptions for the asynchronous reset inputs.

namespace eval ::synthslate_cdc {
    variable max_ns 20.0
}

# Returns the requested pins from a synthesized register group.
proc ::synthslate_cdc::reg_pins {instance reg expected pin_filter} {
    set cells [get_cells -quiet -hierarchical -filter "NAME =~ */${instance}/${reg}_reg*"]
    set name_re [format {/%s/%s_reg(\[[0-9]+\])?$} $instance $reg]
    set matched {}
    foreach cell $cells {
        if {[regexp $name_re [get_property NAME $cell]]} {
            lappend matched $cell
        }
    }
    if {[llength $matched] != $expected} {
        error "SynthSlate CDC: expected $expected registers for $instance/$reg, found [llength $matched]. Check the linked design."
    }
    set pins [get_pins -of_objects $matched -filter $pin_filter]
    if {[llength $pins] != $expected} {
        error "SynthSlate CDC: couldn't resolve $expected pins for $instance/$reg ($pin_filter)."
    }
    return $pins
}

# Returns the clock connected to the selected register.
proc ::synthslate_cdc::domain_clock {instance reg} {
    set pin [reg_pins $instance $reg 1 {REF_PIN_NAME == C}]
    set clk [get_clocks -of_objects $pin]
    if {[llength $clk] != 1} {
        error "SynthSlate CDC: expected exactly one clock on $pin."
    }
    return [lindex $clk 0]
}

# Collects the control/audio signal inputs and reset-synchronizer clear pins.
proc ::synthslate_cdc::targets {} {
    set audio_d {}
    foreach {reg width} {
        r_event_toggle_meta 1
        r_event_command 8
        r_event_data1 8
        r_event_data2 8
        r_event_extra 4
    } {
        lappend audio_d {*}[reg_pins u_allocator $reg $width {REF_PIN_NAME == D}]
    }

    foreach {reg width} {
        r_setting_request_meta 1
        r_setting_word_meta 30
        r_commit_request_meta 1
        r_commit_endpoint_meta 1
    } {
        lappend audio_d {*}[reg_pins u_tables $reg $width {REF_PIN_NAME == D}]
    }

    set ctrl_d {}
    foreach reg {
        r_overrun_meta r_commit_done_meta r_setting_ack_meta
        r_active_a_meta r_active_b_meta
    } {
        lappend ctrl_d {*}[reg_pins u_tables $reg 1 {REF_PIN_NAME == D}]
    }

    set ctrl_clk [domain_clock u_tables r_overrun_meta]
    set audio_clk [domain_clock u_allocator r_event_toggle_meta]
    if {$ctrl_clk eq $audio_clk} {
        error "SynthSlate CDC: the control and audio clocks resolved to the same clock."
    }

    set reset_cells [get_cells -quiet -hierarchical -filter {NAME =~ */audio_reset_sync_0/*r_release_s_reg*}]
    set reset_pins [get_pins -quiet -of_objects $reset_cells -filter {REF_PIN_NAME == CLR}]
    if {[llength $reset_pins] != 3} {
        error "SynthSlate CDC: expected three asynchronous reset synchronizer clear pins."
    }
    return [dict create ctrl_clk $ctrl_clk audio_clk $audio_clk \
        audio_d $audio_d ctrl_d $ctrl_d reset_pins $reset_pins]
}

# Applies 20 ns delay bounds to cross-clock signals and timing exceptions
# to the raw asynchronous reset inputs.
proc ::synthslate_cdc::apply {} {
    variable max_ns
    set t [targets]
    set_max_delay $max_ns -datapath_only -from [dict get $t ctrl_clk] -to [dict get $t audio_d]
    set_max_delay $max_ns -datapath_only -from [dict get $t audio_clk] -to [dict get $t ctrl_d]
    set_false_path -to [dict get $t reset_pins]
    puts "SynthSlate CDC: bounded [llength [dict get $t audio_d]] PS-to-audio and [llength [dict get $t ctrl_d]] audio-to-PS endpoints."
}

if {![info exists ::synthslate_cdc_review_only]} {
    ::synthslate_cdc::apply
}
