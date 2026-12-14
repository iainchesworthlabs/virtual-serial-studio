**Tracy now covers the layers it left out.** The rules engine, the plugin
library, the plugin host, the update feed and the write-access check of a
folder now have zones. The agent and control layers have zones for their wire
format and for a client round trip. The offscreen GUI self-test gained a zone
for the event bridge it drains, and the port list gained one for the cells Qt
reads. A capture of the unit tests fails when one of those zones is missing,
so instrumentation cannot quietly disappear from a library. Four layers still
have no zones: the licence library, the debug server, the call recorder and
the test helper library.
