# The commands board_setup: a value with every character Tcl quotes comes back the same, a refusal keeps the form.
set v {place {{b} "c" $d [e]} brightness 42 auto_location 1}
board_setup put $v
set got [board_setup get]
foreach k {place brightness auto_location} { if {[dict get $got $k] ne [dict get $v $k]} { error "$k: [dict get $got $k]" } }
if {![catch {board_setup put {nothing 1}} e] || $e ne {no field "nothing" in the form}} { error "unknown: $e" }
if {![catch {board_setup put {brightness 1000}} e]} { error "range" }
if {[dict get [board_setup get] brightness] != 42} { error "kept after refusal" }
if {![board_setup connected] || ![board_setup has_time]} { error "host" }
# any text comes back the same, the empty one and every character a list quotes too
foreach t [list {} "\\" "a b\n\tc" "\{" "\}\{" "#1;\"\$\[\]" "\r\v\f" "\\\n"] {
    board_setup put [list notes $t]
    if {[dict get [board_setup get] notes] ne $t} { error "notes: [board_setup get]" }
}
# a refusal anywhere in the dictionary keeps every field, and says which
if {![catch {board_setup put {brightness 10 nothing 1}} e] || [dict get [board_setup get] brightness] != 42} { error "partly put: $e" }
if {$e ne {no field "nothing" in the form}} { error "unknown: $e" }
if {![catch {board_setup put {brightness 1000}} e] || $e ne {the value of "brightness" is not allowed}} { error "refused: $e" }
if {![catch {board_setup put {brightness}} e] || $e ne {put takes a dictionary of the form's fields}} { error "odd: $e" }
# an empty password is written empty
board_setup put {api_key secret}
board_setup put {api_key {}}
if {[dict get [board_setup get] api_key] ne {}} { error "password: [board_setup get]" }
# a value that is no number of the field is refused by its name, and nothing is written
foreach bad {x 99999999999} {
    if {![catch {board_setup put [list auto_location 0 brightness $bad]} e] || $e ne {the value of "brightness" is not allowed}} { error "$bad: $e" }
    if {[dict get [board_setup get] brightness] != 42 || [dict get [board_setup get] auto_location] != 1} { error "kept after $bad" }
}
# a checkbox takes a boolean as Tcl reads one
board_setup put {auto_location no}
if {[dict get [board_setup get] auto_location] ne 0} { error "no: [board_setup get]" }
board_setup put {auto_location true}
if {[dict get [board_setup get] auto_location] ne 1} { error "true: [board_setup get]" }
# an empty dictionary changes nothing
set before [board_setup get]
board_setup put {}
if {[board_setup get] ne $before} { error "empty: [board_setup get]" }
puts ok
