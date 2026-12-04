package require tcltest 2
package require ttrigrams 0.1.0
namespace import ::tcltest::test
::tcltest::testConstraint tcl9 [package vsatisfies [info patchlevel] 9]
::tcltest::testConstraint tcl8 [package vsatisfies [info patchlevel] 8]

test search-1 {Literal and typo matches return document IDs and unique query coverage} -body {
    set index [::ttrigrams::create docs {{web server} {encryption toolkit} aaaaaa}]
    set result [list [$index search web 0] [$index search encrytion 2] [$index search aaaa 0]]
    $index destroy
    set result
} -result {{{document 0 distance 0 shared_trigrams 1 query_trigrams 1}} {{document 1 distance 1 shared_trigrams 5 query_trigrams 7}} {{document 2 distance 0 shared_trigrams 1 query_trigrams 1}}}

test search-2 {Short queries are literal and case folding belongs to callers} -body {
    ::ttrigrams::create docs {tk TCL tcl {}}
    set result [list [docs search tk] [docs search tc 0] [docs search TK] [docs search unknown]]
    docs destroy
    set result
} -result {{{document 0 distance 0 shared_trigrams 0 query_trigrams 0}} {{document 2 distance 0 shared_trigrams 0 query_trigrams 0}} {} {}}

test validation-1 {Validate input and avoid replacing existing commands} -body {
    ::ttrigrams::create docs {}
    set result {}
    foreach command [list {::ttrigrams::create docs {}} [list ::ttrigrams::create bad [list [string repeat a 4097]]] \
        [list ::ttrigrams::create bad [list "a\u0000b"]] {docs search {}} {docs search web -1} {docs search web 3} \
        {docs search web nope} [list docs search [string repeat a 256]] {docs search} {docs destroy extra}] {
        lappend result [catch $command]
    }
    lappend result [expr {![llength [info commands bad]]}]
    docs destroy
    lsort -unique $result
} -result 1

test lifecycle-1 {Renaming and interpreter teardown release indexes} -body {
    set result [namespace eval sample {
        set handle [::ttrigrams::create docs {{web server}}]
        rename $handle renamed
        set count [llength [renamed search web]]
        renamed destroy
        set count
    }]
    namespace delete sample
    interp create child
    child eval [list set auto_path $auto_path]
    child eval {package require ttrigrams; ::ttrigrams::create docs {{a description}}}
    interp delete child
    set result
} -result 1

proc grams {text} {
    set result {}
    for {set i 0} {$i + 2 < [string length $text]} {incr i} {lappend result [string range $text $i [expr {$i+2}]]}
    lsort -unique $result
}
proc words {prefix depth} {
    set result [list $prefix]
    if {$depth} {foreach char {a b} {lappend result {*}[words $prefix$char [expr {$depth-1}]]}}
    return $result
}
proc edit_distance {a b} {
    for {set i 0} {$i <= [string length $a]} {incr i} {set d($i,0) $i}
    for {set j 0} {$j <= [string length $b]} {incr j} {set d(0,$j) $j}
    for {set i 1} {$i <= [string length $a]} {incr i} {
        set pi [expr {$i-1}]
        for {set j 1} {$j <= [string length $b]} {incr j} {
            set pj [expr {$j-1}]
            set cost [expr {[string index $a $pi] ne [string index $b $pj]}]
            set d($i,$j) [expr {min($d($pi,$j)+1,$d($i,$pj)+1,$d($pi,$pj)+$cost)}]
        }
    }
    return $d([string length $a],[string length $b])
}
proc check_search {texts queries args} {
    ::ttrigrams::create original $texts {*}$args
    ::ttrigrams::load docs [original serialize]
    original destroy
    foreach query $queries {
        set qgrams [grams $query]
        foreach limit {0 1 2} {
            set expected {}
            set id -1
            foreach text $texts {
                incr id
                set shared 0
                set dgrams [grams $text]
                foreach gram $qgrams {if {$gram in $dgrams} {incr shared}}
                if {[llength $qgrams] && !$shared} {continue}
                set best 99
                if {[string first $query $text] >= 0} {set best 0
                } elseif {[llength $qgrams]} {
                    for {set start 0} {$start < [string length $text]} {incr start} {
                        for {set end $start} {$end < [string length $text]} {incr end} {
                            set best [expr {min($best,[edit_distance $query [string range $text $start $end]])}]
                        }
                    }
                }
                if {$best <= $limit} {
                    lappend expected [list document $id distance $best shared_trigrams $shared query_trigrams [llength $qgrams]]
                }
            }
            if {[docs search $query $limit] ne $expected} {error "Mismatch for $query / $limit"}
        }
    }
    docs destroy
    return ok
}
test reference-1 {Compare candidates and distances with brute-force substring enumeration} -body {
    check_search [words {} 4] [lrange [words {} 4] 1 end]
} -cleanup {catch {docs destroy}} -result ok

test reference-unicode {Unicode gram counts, substring distances and document order after loading} -constraints tcl9 -body {
    set texts [list {} caféteria 文猫犬鳥 文猫犬鳥 🙂 🙃 🙂🙂🙂🙂 a🙂🙂🙂b 組合 cité "e\u0301abc" "abc\U0010ffff"]
    set queries [list cafe cafeteria 文猫 文猫犬魚 🙂🙂🙃 🙂🙂🙂🙂 🙂🙂🙂x té 組合 éabc "abc\U000fffff"]
    check_search $texts $queries --unit codepoint
} -cleanup {catch {docs destroy}} -result ok

test search-unit {Create selects the postings and search inherits the unit} -constraints tcl9 -body {
    ::ttrigrams::create bytes {café}
    ::ttrigrams::create -unit codepoint points {café}
    ::ttrigrams::create copy {café} --unit codepoint
    list [bytes search café 0] [points search café 0] [points search cafe 1 --unit codepoint] \
        [expr {[copy serialize] eq [points serialize]}] \
        [catch {bytes search café --unit codepoint}] [catch {points search café -unit byte}]
} -cleanup {bytes destroy; points destroy; copy destroy} -result {{{document 0 distance 0 shared_trigrams 3 query_trigrams 3}} {{document 0 distance 0 shared_trigrams 2 query_trigrams 2}} {{document 0 distance 1 shared_trigrams 1 query_trigrams 2}} 1 1 1}

test search-unit-validation {Reject invalid units and malformed Unicode before publishing an index} -constraints tcl9 -body {
    ::ttrigrams::create -unit codepoint docs {}
    set surrogate [format %c 0xD800]
    list [catch {docs search a --unit code}] [catch {docs search a --units byte}] \
        [catch {docs search a 3 -unit codepoint}] [catch {docs search a --unit}] \
        [catch {docs search $surrogate}] [catch {::ttrigrams::create bad [list abc $surrogate] -unit codepoint}] \
        [catch {::ttrigrams::create -unit unknown bad {}}] [info commands bad]
} -cleanup {docs destroy} -result {1 1 1 1 1 1 1 {}}

test snapshot-codepoints {V2 stores decoded scalars and one posting per distinct trigram and document} -constraints tcl9 -body {
    ::ttrigrams::create -unit codepoint original {猫猫猫猫 猫猫猫猫 {}}
    set bytes [original serialize]
    original destroy
    binary scan $bytes @6cu@8I@12I version documents postings
    ::ttrigrams::load copy $bytes
    list $version $documents $postings [expr {[copy serialize] eq $bytes}] [copy search 猫猫猫 0]
} -cleanup {copy destroy} -result {2 3 2 1 {{document 0 distance 0 shared_trigrams 1 query_trigrams 1} {document 1 distance 0 shared_trigrams 1 query_trigrams 1}}}

test snapshot-postings {Loading restores the stored postings directly} -constraints tcl9 -body {
    ::ttrigrams::create -unit codepoint original {猫猫猫}
    # Drop the single posting, retaining the indexed text in a structurally valid v2 snapshot.
    set bytes [string range [original serialize] 0 end-12]
    original destroy
    ::ttrigrams::load docs [string replace $bytes 12 15 [binary format I 0]]
    list [docs search 猫猫猫] [docs search 猫猫]
} -cleanup {docs destroy} -result {{} {{document 0 distance 0 shared_trigrams 0 query_trigrams 0}}}

test snapshot-invalid-codepoints {Reject truncated data, invalid scalars, grams and document IDs} -constraints tcl9 -body {
    ::ttrigrams::create -unit codepoint original {abc}
    set bytes [original serialize]
    original destroy
    for {set i 0} {$i < [string length $bytes]} {incr i} {
        if {![catch {::ttrigrams::load bad [string range $bytes 0 $i-1]}]} {error "accepted truncation $i"}
    }
    foreach {offset hex} {7 01 16 ffffffff 20 00000000 20 0000d800 20 00110000 32 ff 36 ffffffff 40 ffffffff} {
        set value [binary decode hex $hex]
        set invalid [string replace $bytes $offset [expr {$offset+[string length $value]-1}] $value]
        if {![catch {::ttrigrams::load bad $invalid}]} {error "accepted invalid record at $offset"}
    }
    info commands bad
} -result {}

test snapshot-byte-compatibility {A v1 export from 0.2.0 round trips byte for byte} -body {
    set bytes [binary decode hex 545452494700010000000001000000010000000361626361626300000000]
    ::ttrigrams::load index $bytes
    list [expr {[index serialize] eq $bytes}] [index search abc 0]
} -cleanup {index destroy} -result {1 {{document 0 distance 0 shared_trigrams 1 query_trigrams 1}}}

test search-unit-boundary {Byte limits still apply to code-point indexes} -constraints tcl9 -body {
    set query [string repeat 猫 85]
    ::ttrigrams::create -unit codepoint docs [list [string repeat a 4096] "[string repeat b 3841]$query"]
    list [docs search $query 0] [catch {docs search ${query}a}] \
        [catch {::ttrigrams::create -unit codepoint bad [list [string repeat 猫 1366]]}]
} -cleanup {docs destroy} -result {{{document 1 distance 0 shared_trigrams 1 query_trigrams 1}} 1 1}

test search-unit-tcl8 {Tcl 8.6 supports the byte API and v1 snapshots} -constraints tcl8 -body {
    ::ttrigrams::create docs {café}
    set v2 [binary decode hex 54545249470002000000000000000000]
    list [docs search café 0] [catch {docs search café --unit codepoint}] \
        [catch {::ttrigrams::create -unit codepoint bad {}}] [catch {::ttrigrams::load bad $v2}]
} -cleanup {docs destroy} -result {{{document 0 distance 0 shared_trigrams 3 query_trigrams 3}} 1 1 1}

test snapshot-1 {Portable format has deterministic bytes} -body {
    ::ttrigrams::create original {abc}
    set hex [binary encode hex [original serialize]]
    original destroy
    set hex
} -result 545452494700010000000001000000010000000361626361626300000000

test snapshot-2 {Binary file round trip preserves searches and survives producer destruction} -body {
    ::ttrigrams::create original {{web server} {encryption toolkit} {} café {web server}}
    set expected {}
    foreach query {tcl web encrytion café unknown} {lappend expected [original search $query]}
    set bytes [original serialize]
    original destroy
    set channel [open [file join $::tcltest::temporaryDirectory index.bin] wb]
    puts -nonewline $channel $bytes
    close $channel
    set channel [open [file join $::tcltest::temporaryDirectory index.bin] rb]
    set restored [::ttrigrams::load restored [read $channel]]
    close $channel
    file delete [file join $::tcltest::temporaryDirectory index.bin]
    set actual {}
    foreach query {tcl web encrytion café unknown} {lappend actual [$restored search $query]}
    set result [list [expr {$expected eq $actual}] [expr {$bytes eq [$restored serialize]}]]
    $restored destroy
    set result
} -result {1 1}

test snapshot-3 {Invalid data and command collisions do not publish or replace commands} -body {
    ::ttrigrams::create original {abc}
    set bytes [original serialize]
    set rejected {}
    foreach invalid [list {} [string range $bytes 0 5] [string range $bytes 0 end-1] \
            [string replace $bytes 6 6 [binary format c 2]] $bytes\x00] {
        lappend rejected [catch {::ttrigrams::load bad $invalid}]
    }
    lappend rejected [catch {::ttrigrams::load original $bytes}] \
        [catch {original serialize extra}] [expr {[info commands bad] eq {}}]
    original destroy
    lsort -unique $rejected
} -result 1

test snapshot-4 {Empty indexes round trip} -body {
    ::ttrigrams::create original {}
    ::ttrigrams::load restored [original serialize]
    set result [restored search web]
    original destroy
    restored destroy
    set result
} -result {}

test snapshot-5 {Document counts include empty and duplicate texts} -body {
    ::ttrigrams::create original {{} abc abc}
    ::ttrigrams::load restored [original serialize]
    set result [list [original count] [restored count]]
    original destroy
    restored destroy
    set result
} -result {3 3}

test snapshot-boundary {Maximum input length survives serialization} -body {
    set value [string repeat a 4096]
    ::ttrigrams::create original [list $value]
    ::ttrigrams::load restored [original serialize]
    set result [expr {[llength [restored search aaa 0]] == 1}]
    original destroy
    restored destroy
    set result
} -result 1

set failed $::tcltest::numTests(Failed)
::tcltest::cleanupTests
exit [expr {$failed != 0}]
