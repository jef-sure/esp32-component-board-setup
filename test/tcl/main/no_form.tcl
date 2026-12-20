# Without a form: get and put are errors that say so, the other commands work.
set none {no form: board_setup_start() was given none}
if {![catch {board_setup get} e] || $e ne $none} { error "get: $e" }
if {![catch {board_setup put {brightness 10}} e] || $e ne $none} { error "put: $e" }
if {![catch {board_setup put {}} e] || $e ne $none} { error "put of nothing: $e" }
if {![board_setup connected] || ![board_setup has_time]} { error "host" }
puts ok
