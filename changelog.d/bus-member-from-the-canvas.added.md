**Ports join and leave a shared bus from the canvas.** A port that is on no bus can join one that
is there already: right-click the port and choose **Add to a bus**, then the bus it should join.
With one bus in the setup the item reads **Add to the bus with <port>** and there is no submenu. The
menu of a bus has the same edit the other way round, with one **Add <port> to the bus** item for
every port that is on no bus. To part one from the bus, right-click a bus of three or more ports and
choose **Take <port> off the bus**; the same item is in the menu of a port on such a bus. A bus of
two ports has no port to spare, so neither menu offers it: remove the bus when two stations are no
longer wanted. The bus keeps its id, its delay, its jitter and its counters, and the ports already on
it are not disturbed; a port taken off stays on the canvas with the link it had. **Undo** puts either
edit back. A bus that already holds 64 ports says so, because that is the most one bus can hold.
Dragging a wire from a port onto a bus member and choosing **Add <port> to the bus with <port>** does
the same thing, as it did before.
