**A trace that misses a zone it promised now fails the run.** CI checks each
profiling capture against the zones its profile names in
`perf/required-zones.json`. The report ran through a pipe, so a missing zone
only printed a line and the job passed. That is fixed. The GUI self-test now
draws one canvas frame, so a GUI capture really reaches the canvas paint zone.
A listed zone that stops being reached now fails the run, whoever made the
change.
