#!/usr/bin/env wish

namespace eval ::rook_scope {
    variable max_bytes 4096
    variable poll_milliseconds 250
    variable square_size 40
    variable margin 14
    variable scope_path ""
    variable last_seen_bytes ""
    variable last_good_state ""
    variable last_error ""
    variable canvas ""
    variable images

    array set bitmap_bytes {
        p {
            0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
            0x00,0x40,0x00,0x00, 0x00,0xf0,0x01,0x00,
            0x00,0xf8,0x03,0x00, 0x00,0xf8,0x03,0x00,
            0x00,0xfc,0x07,0x00, 0x00,0xf8,0x03,0x00,
            0x00,0xf8,0x03,0x00, 0x00,0xf0,0x01,0x00,
            0x00,0xf8,0x01,0x00, 0x00,0xf8,0x01,0x00,
            0x00,0xf8,0x01,0x00, 0x00,0xfc,0x01,0x00,
            0x00,0xfc,0x03,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xfc,0x03,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xff,0x0f,0x00,
            0x80,0xff,0x1f,0x00, 0xc0,0xff,0x3f,0x00,
            0xc0,0xff,0x7f,0x00, 0xc0,0xff,0x7f,0x00,
            0xc0,0xff,0x7f,0x00, 0xf0,0xff,0xff,0x01,
            0xf0,0xff,0xff,0x01, 0x00,0x00,0x00,0x00
        }
        n {
            0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
            0x00,0x00,0x00,0x00, 0x00,0x20,0x00,0x00,
            0x00,0x70,0x00,0x00, 0x00,0xf8,0x00,0x00,
            0x00,0xdc,0x03,0x00, 0x00,0xcc,0x1d,0x00,
            0x00,0xc4,0x38,0x00, 0x00,0xc4,0x1d,0x00,
            0x00,0xe4,0x1f,0x00, 0x00,0xf4,0x0c,0x00,
            0x00,0x7c,0x00,0x00, 0x00,0x3e,0x00,0x00,
            0x00,0x3e,0x00,0x00, 0x00,0x7e,0x00,0x00,
            0x00,0xff,0x00,0x00, 0x00,0xff,0x01,0x00,
            0x00,0xff,0x03,0x00, 0x00,0xff,0x07,0x00,
            0x80,0xff,0x0f,0x00, 0x80,0xff,0x1f,0x00,
            0x80,0xff,0x3f,0x00, 0xc0,0xff,0x3f,0x00,
            0xc0,0xff,0x7f,0x00, 0xf0,0xff,0xff,0x01,
            0xf0,0xff,0xff,0x01, 0x00,0x00,0x00,0x00
        }
        b {
            0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
            0x00,0x20,0x00,0x00, 0x00,0x70,0x00,0x00,
            0x00,0xf8,0x00,0x00, 0x00,0xec,0x01,0x00,
            0x00,0xee,0x03,0x00, 0x00,0xdf,0x07,0x00,
            0x00,0xdf,0x0f,0x00, 0x00,0xbf,0x0f,0x00,
            0x00,0xbe,0x07,0x00, 0x00,0x7e,0x07,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xf8,0x01,0x00, 0x00,0xf0,0x00,0x00,
            0x00,0xf0,0x00,0x00, 0x00,0xf8,0x01,0x00,
            0x00,0xf8,0x01,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xff,0x0f,0x00,
            0x80,0xff,0x1f,0x00, 0xc0,0xff,0x3f,0x00,
            0xe0,0xff,0xff,0x00, 0xe0,0xff,0xff,0x00,
            0xe0,0xff,0xff,0x00, 0x00,0x00,0x00,0x00
        }
        r {
            0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
            0x00,0x00,0x00,0x00, 0x60,0x18,0x63,0x00,
            0x60,0x18,0x63,0x00, 0x60,0x18,0x63,0x00,
            0xe0,0xff,0x7f,0x00, 0xe0,0xff,0x7f,0x00,
            0xe0,0xff,0x7f,0x00, 0x00,0xff,0x0f,0x00,
            0x00,0xff,0x0f,0x00, 0x00,0xff,0x0f,0x00,
            0x00,0xff,0x0f,0x00, 0x00,0xff,0x0f,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0xc0,0xff,0x7f,0x00, 0xc0,0xff,0x7f,0x00,
            0xc0,0xff,0x7f,0x00, 0xc0,0xff,0x7f,0x00,
            0xf0,0xff,0xff,0x01, 0xf0,0xff,0xff,0x01,
            0xf0,0xff,0xff,0x01, 0x00,0x00,0x00,0x00
        }
        q {
            0x00,0x00,0x00,0x00, 0x00,0x04,0x04,0x00,
            0x20,0x0e,0x8e,0x00, 0x70,0x1f,0xdf,0x01,
            0xf8,0x0e,0xee,0x03, 0x70,0x04,0xc6,0x01,
            0x20,0x0e,0xc3,0x00, 0x40,0x9e,0x27,0x00,
            0xc0,0x9e,0x37,0x00, 0xc0,0xff,0x3f,0x00,
            0xc0,0xff,0x3f,0x00, 0xc0,0xff,0x1f,0x00,
            0x80,0xff,0x1f,0x00, 0x80,0xff,0x1f,0x00,
            0x80,0xff,0x1f,0x00, 0x80,0xff,0x1f,0x00,
            0x00,0xff,0x0f,0x00, 0x00,0xff,0x0f,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xff,0x0f,0x00,
            0x00,0xff,0x0f,0x00, 0x00,0xff,0x0f,0x00,
            0x80,0xff,0x1f,0x00, 0x80,0xff,0x1f,0x00,
            0xe0,0xff,0xff,0x00, 0xe0,0xff,0xff,0x00,
            0xe0,0xff,0xff,0x00, 0x00,0x00,0x00,0x00
        }
        k {
            0x00,0x00,0x00,0x00, 0x00,0xf0,0x00,0x00,
            0x00,0xf0,0x00,0x00, 0x00,0xf0,0x00,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0x00,0xf0,0x00,0x00, 0x00,0xf0,0x00,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x07,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xfe,0x03,0x00,
            0x00,0xfc,0x03,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xfc,0x03,0x00, 0x00,0xfc,0x03,0x00,
            0x00,0xfe,0x07,0x00, 0x00,0xff,0x07,0x00,
            0x00,0xff,0x0f,0x00, 0x80,0xff,0x1f,0x00,
            0x80,0xff,0x1f,0x00, 0xc0,0xff,0x7f,0x00,
            0xc0,0xff,0x7f,0x00, 0xf0,0xff,0xff,0x01,
            0xf0,0xff,0xff,0x01, 0x00,0x00,0x00,0x00
        }
    }
}

proc ::rook_scope::usage {} {
    puts stderr "usage: rook-scope FILE"
    puts stderr "       tclsh rook-scope.tcl --validate FILE"
    puts stderr "       tclsh rook-scope.tcl --self-test"
    exit 64
}

proc ::rook_scope::normalise_scope_path {path} {
    if {$path eq "" || [regexp {[\x00-\x1f\x7f]} $path]} {
        error "scope path is empty or contains a control byte"
    }
    return [file normalize $path]
}

proc ::rook_scope::read_snapshot {path} {
    variable max_bytes
    if {![catch {file lstat $path status}] && $status(type) ne "file"} {
        error "scope path is not a regular file"
    }
    set channel [open $path r]
    set read_code [catch {
        fconfigure $channel -translation binary -encoding binary
        read $channel [expr {$max_bytes + 1}]
    } bytes]
    set close_code [catch {close $channel} close_error]
    if {$read_code} {
        error $bytes
    }
    if {$close_code} {
        error $close_error
    }
    if {[string length $bytes] > $max_bytes} {
        error "snapshot exceeds 4096 bytes"
    }
    return $bytes
}

proc ::rook_scope::field {line name} {
    set prefix "$name\t"
    if {[regexp -all {\t} $line] != 1} {
        error "$name record must contain one tab"
    }
    if {[string range $line 0 [expr {[string length $prefix] - 1}]] ne
            $prefix} {
        error "expected $name record"
    }
    set value [string range $line [string length $prefix] end]
    if {$value eq ""} {
        error "$name record is empty"
    }
    return $value
}

proc ::rook_scope::parse_fen {fen} {
    set fields [split $fen " "]
    if {[llength $fields] != 6} {
        error "FEN must contain six fields"
    }
    set placement [lindex $fields 0]
    set active [lindex $fields 1]
    set castling [lindex $fields 2]
    set en_passant [lindex $fields 3]
    set halfmove [lindex $fields 4]
    set fullmove [lindex $fields 5]

    if {$active ne "w" && $active ne "b"} {
        error "invalid active colour"
    }
    if {$castling ne "-" &&
            ($castling eq "" || ![regexp {^K?Q?k?q?$} $castling])} {
        error "invalid castling rights"
    }
    if {![regexp {^(-|[a-h][36])$} $en_passant]} {
        error "invalid en-passant square"
    }
    if {![regexp {^(0|[1-9][0-9]*)$} $halfmove]} {
        error "invalid halfmove clock"
    }
    if {![regexp {^[1-9][0-9]*$} $fullmove]} {
        error "invalid fullmove number"
    }

    set ranks [split $placement /]
    if {[llength $ranks] != 8} {
        error "piece placement must contain eight ranks"
    }
    set pieces [dict create]
    set white_kings 0
    set black_kings 0
    set rank_number 8
    foreach rank_text $ranks {
        if {[regexp {[1-8][1-8]} $rank_text]} {
            error "adjacent empty runs are not canonical FEN"
        }
        set file_number 0
        foreach symbol [split $rank_text ""] {
            if {[regexp {^[1-8]$} $symbol]} {
                incr file_number $symbol
            } elseif {[string first $symbol "prnbqkPRNBQK"] >= 0} {
                if {$file_number >= 8} {
                    error "rank expands beyond eight files"
                }
                if {($rank_number == 1 || $rank_number == 8) &&
                        [string tolower $symbol] eq "p"} {
                    error "pawn occupies a back rank"
                }
                if {$symbol eq "K"} { incr white_kings }
                if {$symbol eq "k"} { incr black_kings }
                set square [format "%c%d" \
                    [expr {97 + $file_number}] $rank_number]
                dict set pieces $square $symbol
                incr file_number
            } else {
                error "invalid piece-placement symbol"
            }
            if {$file_number > 8} {
                error "rank expands beyond eight files"
            }
        }
        if {$file_number != 8} {
            error "rank does not expand to eight files"
        }
        incr rank_number -1
    }
    if {$white_kings != 1 || $black_kings != 1} {
        error "FEN must contain one king of each colour"
    }
    foreach {right king_square king rook_square rook} {
        K e1 K h1 R
        Q e1 K a1 R
        k e8 k h8 r
        q e8 k a8 r
    } {
        if {[string first $right $castling] >= 0 &&
                (![dict exists $pieces $king_square] ||
                 [dict get $pieces $king_square] ne $king ||
                 ![dict exists $pieces $rook_square] ||
                 [dict get $pieces $rook_square] ne $rook)} {
            error "castling right lacks its home king or rook"
        }
    }
    if {$en_passant ne "-"} {
        set file [string index $en_passant 0]
        if {($active eq "w" && [string index $en_passant 1] ne "6") ||
                ($active eq "b" && [string index $en_passant 1] ne "3")} {
            error "en-passant rank disagrees with active colour"
        }
        if {[dict exists $pieces $en_passant]} {
            error "en-passant target is occupied"
        }
        set pawn_square "$file[expr {$active eq "w" ? 5 : 4}]"
        set pawn [expr {$active eq "w" ? "p" : "P"}]
        if {![dict exists $pieces $pawn_square] ||
                [dict get $pieces $pawn_square] ne $pawn} {
            error "en-passant target lacks the advanced pawn"
        }
    }
    return $pieces
}

proc ::rook_scope::validate_move {value name} {
    if {$value eq "-"} {
        return $value
    }
    if {![regexp {^[a-h][1-8][a-h][1-8][qrbn]?$} $value]} {
        error "$name move is not canonical UCI"
    }
    if {[string range $value 0 1] eq [string range $value 2 3]} {
        error "$name move has one square"
    }
    return $value
}

proc ::rook_scope::parse_snapshot {bytes} {
    if {$bytes eq "" || [string index $bytes end] ne "\n"} {
        error "snapshot is not LF terminated"
    }
    if {[regexp {[^\x09\x0a\x20-\x7e]} $bytes]} {
        error "snapshot contains a non-ASCII or control byte"
    }
    set lines [split [string range $bytes 0 end-1] "\n"]
    if {[llength $lines] != 4} {
        error "snapshot must contain exactly four records"
    }
    if {[lindex $lines 0] ne "ROOKSCOPE\t1"} {
        error "unsupported snapshot header"
    }
    set fen [field [lindex $lines 1] fen]
    set last [validate_move [field [lindex $lines 2] last] last]
    set candidate [validate_move \
        [field [lindex $lines 3] candidate] candidate]
    set pieces [parse_fen $fen]
    return [dict create fen $fen pieces $pieces last $last \
                 candidate $candidate]
}

proc ::rook_scope::bitmap_source {kind} {
    variable bitmap_bytes
    return [format {#define rook_%s_width 28
#define rook_%s_height 28
static unsigned char rook_%s_bits[] = {
%s
};} $kind $kind $kind $bitmap_bytes($kind)]
}

proc ::rook_scope::validate_bitmap_data {} {
    variable bitmap_bytes
    set kinds [lsort [array names bitmap_bytes]]
    if {$kinds ne "b k n p q r"} {
        error "piece bitmap set is incomplete"
    }
    foreach kind $kinds {
        set bytes [regexp -all -inline {0x[0-9a-f][0-9a-f]} \
                       $bitmap_bytes($kind)]
        if {[llength $bytes] != 112} {
            error "$kind bitmap is not a 28 by 28 XBM"
        }
        if {[lsearch -not -exact $bytes "0x00"] < 0} {
            error "$kind bitmap is empty"
        }
        set source [bitmap_source $kind]
        if {![string match "#define rook_${kind}_width 28*" $source]} {
            error "$kind XBM header is invalid"
        }
    }
    return 1
}

proc ::rook_scope::square_colour {file_number rank_number} {
    if {[expr {($file_number + $rank_number) % 2}] == 1} {
        return "#77a26d"
    }
    return "#c8c365"
}

proc ::rook_scope::create_piece_images {} {
    variable images
    foreach kind {p n b r q k} {
        set source [bitmap_source $kind]
        set white [string toupper $kind]
        set images($white) [image create bitmap -data $source \
                                -foreground "#ffffcc"]
        set images($kind) [image create bitmap -data $source \
                               -foreground "#202020"]
    }
}

proc ::rook_scope::square_box {square} {
    variable margin
    variable square_size
    scan $square "%c%d" file_code rank_number
    set file_number [expr {$file_code - 97}]
    set x0 [expr {$margin + $file_number * $square_size}]
    set y0 [expr {$margin + (8 - $rank_number) * $square_size}]
    return [list $x0 $y0 [expr {$x0 + $square_size}] \
                 [expr {$y0 + $square_size}]]
}

proc ::rook_scope::move_squares {move} {
    if {$move eq "-"} {
        return [list]
    }
    return [list [string range $move 0 1] [string range $move 2 3]]
}

proc ::rook_scope::draw_piece {square piece} {
    variable canvas
    variable images
    foreach {x0 y0 x1 y1} [square_box $square] break
    set x [expr {($x0 + $x1) / 2}]
    set y [expr {($y0 + $y1) / 2}]
    if {$piece eq [string toupper $piece]} {
        set shadow [string tolower $piece]
    } else {
        set shadow [string toupper $piece]
    }
    $canvas create image [expr {$x + 1}] [expr {$y + 1}] \
        -image $images($shadow)
    $canvas create image $x $y -image $images($piece)
}

proc ::rook_scope::draw_overlay {move colour dash} {
    variable canvas
    foreach square [move_squares $move] {
        foreach {x0 y0 x1 y1} [square_box $square] break
        if {$dash eq ""} {
            $canvas create rectangle [expr {$x0 + 2}] [expr {$y0 + 2}] \
                [expr {$x1 - 2}] [expr {$y1 - 2}] -outline $colour -width 3
        } else {
            $canvas create rectangle [expr {$x0 + 2}] [expr {$y0 + 2}] \
                [expr {$x1 - 2}] [expr {$y1 - 2}] -outline $colour \
                -width 2 -dash $dash
        }
    }
}

proc ::rook_scope::draw_position {snapshot} {
    variable canvas
    variable margin
    variable square_size
    $canvas delete all

    set last [dict get $snapshot last]
    set candidate [dict get $snapshot candidate]
    set last_squares [move_squares $last]

    for {set rank 8} {$rank >= 1} {incr rank -1} {
        for {set file 0} {$file < 8} {incr file} {
            set x0 [expr {$margin + $file * $square_size}]
            set y0 [expr {$margin + (8 - $rank) * $square_size}]
            set square [format "%c%d" [expr {97 + $file}] $rank]
            if {[lsearch -exact $last_squares $square] >= 0} {
                set fill "#ffff00"
            } else {
                set fill [square_colour $file $rank]
            }
            $canvas create rectangle $x0 $y0 \
                [expr {$x0 + $square_size}] [expr {$y0 + $square_size}] \
                -fill $fill -outline $fill
        }
    }

    set board_end [expr {$margin + 8 * $square_size}]
    for {set file 0} {$file < 8} {incr file} {
        $canvas create text \
            [expr {$margin + $file * $square_size + $square_size / 2}] \
            [expr {$board_end + 7}] -text [format "%c" [expr {97 + $file}]] \
            -font {Helvetica 9} -fill "#303030"
    }
    for {set rank 8} {$rank >= 1} {incr rank -1} {
        $canvas create text 7 \
            [expr {$margin + (8 - $rank) * $square_size + $square_size / 2}] \
            -text $rank -font {Helvetica 9} -fill "#303030"
    }

    set pieces [dict get $snapshot pieces]
    dict for {square piece} $pieces {
        draw_piece $square $piece
    }
    draw_overlay $candidate "#ff0000" {4 3}
}

proc ::rook_scope::draw_waiting {} {
    variable canvas
    variable margin
    variable square_size
    set extent [expr {2 * $margin + 8 * $square_size}]
    $canvas delete all
    $canvas create text [expr {$extent / 2}] [expr {$extent / 2}] \
        -text "waiting for ROOK" -font {Helvetica 10 bold} -fill "#3b3b3b"
}

proc ::rook_scope::consider_snapshot {bytes} {
    variable last_good_state
    variable last_seen_bytes
    if {$bytes eq $last_seen_bytes} {
        return ""
    }
    if {[catch {parse_snapshot $bytes} snapshot]} {
        set last_seen_bytes $bytes
        error "invalid snapshot; keeping last position"
    }
    if {$snapshot eq $last_good_state} {
        set last_seen_bytes $bytes
        return ""
    }
    return $snapshot
}

proc ::rook_scope::commit_snapshot {bytes snapshot} {
    variable last_good_state
    variable last_seen_bytes
    set last_good_state $snapshot
    set last_seen_bytes $bytes
}

proc ::rook_scope::poll_once {} {
    variable scope_path
    set bytes [read_snapshot $scope_path]
    set snapshot [consider_snapshot $bytes]
    if {$snapshot ne ""} {
        draw_position $snapshot
        commit_snapshot $bytes $snapshot
    }
}

proc ::rook_scope::poll {} {
    variable last_error
    variable poll_milliseconds
    set code [catch {poll_once} message]
    after $poll_milliseconds ::rook_scope::poll
    if {$code} {
        if {$message ne $last_error} {
            puts stderr "rook-scope: $message"
        }
        set last_error $message
    } else {
        set last_error ""
    }
}

proc ::rook_scope::create_window {} {
    variable canvas
    variable margin
    variable square_size
    set extent [expr {2 * $margin + 8 * $square_size}]
    wm title . "ROOK // SCOPE"
    wm resizable . 0 0
    option add *Background "#bdbdbd"
    frame .bezel -background "#bdbdbd" -borderwidth 4 -relief raised
    frame .bezel.board -background "#9b9b9b" -borderwidth 3 -relief sunken
    set canvas .bezel.board.canvas
    canvas $canvas -width $extent -height $extent -background "#bdbdbd" \
        -borderwidth 0 -highlightthickness 0
    pack $canvas
    pack .bezel.board -padx 5 -pady 5
    pack .bezel -padx 3 -pady 3
    create_piece_images
    draw_waiting
}

proc ::rook_scope::mock_canvas {operation args} {
    variable mock_counts
    if {$operation eq "delete"} {
        incr mock_counts(delete)
    } elseif {$operation eq "create"} {
        incr mock_counts([lindex $args 0])
    } else {
        error "unexpected canvas operation in self-test"
    }
    return 1
}

proc ::rook_scope::validate_static_data {} {
    variable canvas
    variable images
    variable last_good_state
    variable last_seen_bytes
    variable mock_counts
    validate_bitmap_data
    if {[square_colour 0 1] ne "#77a26d" ||
            [square_colour 0 8] ne "#c8c365"} {
        error "board colour orientation is invalid"
    }
    if {[square_box a8] ne "14 14 54 54" ||
            [square_box h1] ne "294 294 334 334"} {
        error "board geometry is invalid"
    }

    set initial [join [list \
        "ROOKSCOPE\t1" \
        "fen\trnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" \
        "last\t-" \
        "candidate\t-"] "\n"]
    append initial "\n"
    set candidate [join [list \
        "ROOKSCOPE\t1" \
        "fen\trnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" \
        "last\t-" \
        "candidate\te2e4"] "\n"]
    append candidate "\n"
    set invalid [string map {"ROOKSCOPE\t1" "ROOKSCOPE\t2"} $initial]

    set last_seen_bytes ""
    set last_good_state ""
    set first [consider_snapshot $initial]
    if {$first eq ""} {
        error "first valid snapshot was not accepted"
    }
    commit_snapshot $initial $first
    if {[consider_snapshot $initial] ne ""} {
        error "unchanged snapshot requested a redraw"
    }
    if {![catch {consider_snapshot $invalid}]} {
        error "malformed snapshot was accepted"
    }
    if {$last_good_state ne $first} {
        error "malformed snapshot replaced the last valid state"
    }
    if {[consider_snapshot $invalid] ne ""} {
        error "unchanged malformed snapshot was reconsidered"
    }
    if {[consider_snapshot $initial] ne ""} {
        error "restored identical snapshot requested a redraw"
    }
    set second [consider_snapshot $candidate]
    if {$second eq "" || $second eq $first} {
        error "changed snapshot was not accepted"
    }
    commit_snapshot $candidate $second

    set canvas ::rook_scope::mock_canvas
    foreach piece {P N B R Q K p n b r q k} {
        set images($piece) "mock-$piece"
    }
    catch {array unset mock_counts}
    array set mock_counts {delete 0 rectangle 0 image 0 text 0}
    draw_position $second
    if {$mock_counts(delete) != 1 || $mock_counts(rectangle) != 66 ||
            $mock_counts(image) != 64 || $mock_counts(text) != 16} {
        error "canvas drawing command counts are invalid"
    }
    return 1
}

if {$argc == 1 && [lindex $argv 0] eq "--self-test"} {
    if {[catch {::rook_scope::validate_static_data} message]} {
        puts stderr "rook-scope: $message"
        exit 1
    }
    puts "rook-scope: static checks passed"
    exit 0
}

if {$argc == 2 && [lindex $argv 0] eq "--validate"} {
    if {[catch {
        set path [::rook_scope::normalise_scope_path [lindex $argv 1]]
        set bytes [::rook_scope::read_snapshot $path]
        ::rook_scope::parse_snapshot $bytes
    } message]} {
        puts stderr "rook-scope: $message"
        exit 65
    }
    puts "ROOKSCOPE 1: valid"
    exit 0
}

if {$argc != 1} {
    ::rook_scope::usage
}

if {[catch {
    set ::rook_scope::scope_path \
        [::rook_scope::normalise_scope_path [lindex $argv 0]]
} message]} {
    puts stderr "rook-scope: $message"
    exit 64
}
package require Tk
::rook_scope::create_window
::rook_scope::poll
