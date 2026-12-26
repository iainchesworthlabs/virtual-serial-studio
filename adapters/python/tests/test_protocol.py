# SPDX-License-Identifier: GPL-3.0-or-later
"""The client against a gateway that this file plays, over a socket pair, and
the transports' time limits.  No program of the project is started.

The gateway side is a plain socket: a test puts the bytes of the replies it
wants into it before the client asks, or has a timer put them in later.
"""

import json
import os
import socket
import sys
import threading
import time
import unittest
import unittest.mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir))

from vss_control import Client, ControlError, EngineError, TransportError  # noqa: E402
from vss_control import _token, _transport  # noqa: E402
from vss_control._frame import FrameReader, encode_frame  # noqa: E402
from vss_control._transport import SocketTransport  # noqa: E402

# The form of a token.  Nothing made it.
GOOD_TOKEN = "vsst2_" + "a" * 13 + "_" + "z" * 52

HELLO = {
    "api": 1,
    "version": "test",
    "principal": "local:1000",
    "scopes": ["monitor", "monitor.data"],
    "features": ["expect.bytes"],
}


def frame(header, blob=b""):
    return encode_frame(json.dumps(header).encode("utf-8"), blob)


def reply(request_id, kind, **fields):
    header = {"id": request_id, "reply": kind}
    header.update(fields)
    return frame(header)


def error(request_id, code, message="refused", retryable=False):
    return reply(
        request_id,
        "error",
        error={"code": code, "message": message, "retryable": retryable},
    )


def batch(seq, events=(), blob=b""):
    return frame(
        {
            "event": "batch",
            "seq": seq,
            "revision": 1,
            "dropped": 0,
            "time": {"mono_ns": 1, "wall_ms": 2},
            "events": list(events),
        },
        blob,
    )


class Setup(unittest.TestCase):
    """A client at one end of a socket pair and the test at the other."""

    def setUp(self):
        self.gateway, near = socket.socketpair()
        self.gateway.settimeout(5)
        self.addCleanup(self.gateway.close)
        self.reader = FrameReader()
        self.near = near
        self.transport = SocketTransport(near)

    def greet(self, timeout=5.0):
        self.gateway.sendall(reply(1, "hello", **HELLO))
        client = Client._greet(self.transport, timeout, "test", None)
        # Not `close`: it asks the gateway to end the session and would wait
        # for an answer that nothing here gives.
        self.addCleanup(client._abort)
        self.hello_header, _ = self.read_request()
        return client

    def read_request(self):
        """The next request the client sent, as (header, blob)."""
        while True:
            found = self.reader.next()
            if found is not None:
                return json.loads(found.header), found.blob
            data = self.gateway.recv(65536)
            if not data:
                raise AssertionError("the client closed the connection")
            self.reader.feed(data)

    def assert_closed_by_client(self):
        self.gateway.settimeout(5)
        while True:
            data = self.gateway.recv(65536)
            if not data:
                return


class ConversationTests(Setup):
    def test_hello_and_request_ids_count_up(self):
        client = self.greet()
        self.assertEqual(client.hello["principal"], "local:1000")
        self.assertEqual(client.hello["features"], ["expect.bytes"])
        self.gateway.sendall(
            reply(
                2,
                "status",
                uptime_ms=5,
                sessions=1,
                agent={"running": True, "version": "t"},
                licence={"edition": "community", "state": "none"},
            )
        )
        self.gateway.sendall(reply(3, "done"))
        self.assertEqual(client.status()["agent"]["running"], True)
        client.remove_port("p_1")
        first, _ = self.read_request()
        second, _ = self.read_request()
        self.assertEqual((first["id"], first["op"]), (2, "status"))
        self.assertEqual((second["id"], second["op"], second["port"]), (3, "ports.remove", "p_1"))

    def test_a_hello_with_a_token_names_it_and_signs_the_challenge(self):
        secret = "b" * 52
        self.gateway.sendall(reply(1, "challenge", challenge="05" * 32))
        self.gateway.sendall(reply(2, "hello", **HELLO))
        client = Client._greet(self.transport, 5.0, "my program", ("a" * 13, secret))
        self.addCleanup(client._abort)
        first, _ = self.read_request()
        self.assertEqual(first, {"id": 1, "op": "hello", "api": 1, "client": "my program", "token_id": "a" * 13})
        second, _ = self.read_request()
        wanted = _token.answer_challenge("a" * 13, secret, "local", b"\x05" * 32).hex()
        self.assertEqual(second, {"id": 2, "op": "hello.prove", "signature": wanted})
        # Nothing the client holds is the secret, and it was never sent.
        for text in (repr(vars(client)), repr(client), repr(first), repr(second)):
            self.assertNotIn(secret, text)

    def expect_no_proof_after(self, answer):
        self.gateway.sendall(answer)
        with self.assertRaises(ControlError):
            Client._greet(self.transport, 5.0, "test", ("a" * 13, "b" * 52))
        self.read_request()
        self.assertIsNone(self.reader.next())
        self.assertEqual(self.gateway.recv(65536), b"")

    def test_a_gateway_that_sends_no_challenge_gets_no_proof(self):
        self.expect_no_proof_after(reply(1, "hello", **HELLO))

    def test_a_challenge_of_the_wrong_size_gets_no_proof(self):
        self.expect_no_proof_after(reply(1, "challenge", challenge="05" * 31))

    def test_no_token_means_no_token_field(self):
        self.greet()
        self.assertEqual(self.hello_header, {"id": 1, "op": "hello", "api": 1, "client": "test"})

    def test_a_refused_hello_raises_and_closes(self):
        token = "b" * 52
        self.gateway.sendall(error(1, "unauthenticated", "not authenticated"))
        with self.assertRaises(ControlError) as caught:
            Client._greet(self.transport, 5.0, "test", ("a" * 13, token))
        self.assertEqual(caught.exception.code, "unauthenticated")
        self.assertNotIn(token, str(caught.exception))
        self.assertNotIn(token, repr(caught.exception))
        self.assertNotIn(token, repr(caught.exception.__dict__))
        self.assert_closed_by_client()

    def test_another_version_of_the_api_is_refused(self):
        self.gateway.sendall(reply(1, "hello", **dict(HELLO, api=2)))
        with self.assertRaises(ControlError) as caught:
            Client._greet(self.transport, 5.0, "test", None)
        self.assertEqual(caught.exception.code, "unsupported")
        self.assert_closed_by_client()

    def test_an_error_reply_keeps_the_connection(self):
        client = self.greet()
        self.gateway.sendall(error(2, "forbidden", "not allowed"))
        self.gateway.sendall(error(3, "engine.not_found", "the engine refused the request"))
        self.gateway.sendall(reply(4, "done"))
        with self.assertRaises(ControlError) as caught:
            client.create_port("a")
        self.assertEqual(
            (type(caught.exception), caught.exception.code, caught.exception.retryable),
            (ControlError, "forbidden", False),
        )
        with self.assertRaises(EngineError) as caught:
            client.remove_port("p_9")
        self.assertEqual(caught.exception.code, "engine.not_found")
        client.remove_port("p_1")

    def test_a_reply_for_another_request_is_skipped(self):
        client = self.greet()
        self.gateway.sendall(reply(77, "done"))
        self.gateway.sendall(reply(2, "created", created="p_5"))
        self.assertEqual(client.create_port("a"), "p_5")

    def test_the_wrong_kind_of_reply_is_a_protocol_error(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        with self.assertRaises(TransportError) as caught:
            client.create_port("a")
        self.assertEqual(caught.exception.code, "protocol_error")
        self.assert_closed_by_client()

    def test_an_error_without_an_id_ends_the_session(self):
        client = self.greet()
        self.gateway.sendall(error(0, "busy", "too many sessions", True))
        with self.assertRaises(ControlError) as caught:
            client.status()
        self.assertEqual((caught.exception.code, caught.exception.retryable), ("busy", True))
        with self.assertRaises(TransportError) as again:
            client.status()
        self.assertEqual(again.exception.code, "connection_closed")
        self.assert_closed_by_client()

    def test_the_gateway_closing_is_connection_closed(self):
        client = self.greet()
        self.gateway.close()
        with self.assertRaises(TransportError) as caught:
            client.status()
        self.assertEqual(caught.exception.code, "connection_closed")
        with self.assertRaises(TransportError):
            client.next_events(0)

    def test_closing_twice_is_fine_and_a_closed_client_says_so(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        client.close()
        client.close()
        with self.assertRaises(TransportError) as caught:
            client.status()
        self.assertEqual(caught.exception.code, "connection_closed")

    def test_the_context_manager_closes(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        with client:
            pass
        self.assertIn("closed", repr(client))
        self.assert_closed_by_client()

    def test_close_asks_the_gateway_to_end_the_session_first(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        client.close()
        header, blob = self.read_request()
        self.assertEqual(header, {"id": 2, "op": "session.close"})
        self.assertEqual(blob, b"")
        self.assert_closed_by_client()
        # The second close sends nothing: the client is closed.
        client.close()

    def test_close_ignores_an_error_from_the_gateway(self):
        client = self.greet()
        self.gateway.sendall(error(2, "unsupported", "no such operation"))
        client.close()
        header, _ = self.read_request()
        self.assertEqual(header["op"], "session.close")
        self.assert_closed_by_client()
        self.assertIn("closed", repr(client))

    def test_close_ignores_a_reply_that_is_not_one(self):
        client = self.greet()
        self.gateway.sendall(frame({"id": 2}))
        client.close()
        self.assert_closed_by_client()

    def test_close_does_not_wait_longer_than_a_call_may(self):
        client = self.greet(timeout=0.3)
        started = time.monotonic()
        client.close()
        self.assertLess(time.monotonic() - started, 5)
        header, _ = self.read_request()
        self.assertEqual(header["op"], "session.close")
        self.assert_closed_by_client()

    def test_close_reads_past_a_batch_to_the_answer(self):
        client = self.greet()
        self.gateway.sendall(batch(1))
        self.gateway.sendall(reply(2, "done"))
        client.close()
        self.assert_closed_by_client()

    def test_close_of_a_connection_the_gateway_ended_sends_nothing_and_does_not_raise(self):
        client = self.greet()
        self.gateway.sendall(error(0, "busy", "too many sessions", True))
        with self.assertRaises(ControlError):
            client.status()
        self.read_request()
        client.close()
        self.assert_closed_by_client()


class FramingFailureTests(Setup):
    def test_an_oversized_length_closes_the_connection(self):
        client = self.greet()
        self.gateway.sendall((1 << 30).to_bytes(4, "little"))
        with self.assertRaises(TransportError) as caught:
            client.status()
        self.assertEqual(caught.exception.code, "protocol_error")
        self.assertIn("oversized_frame", str(caught.exception))
        self.assert_closed_by_client()

    def test_a_bad_header_size_closes_the_connection(self):
        client = self.greet()
        self.gateway.sendall((8).to_bytes(4, "little") + (99).to_bytes(4, "little"))
        with self.assertRaises(TransportError) as caught:
            client.status()
        self.assertEqual(caught.exception.code, "protocol_error")
        self.assert_closed_by_client()

    def junk(self, payload):
        client = self.greet()
        self.gateway.sendall(encode_frame(payload))
        with self.assertRaises(TransportError) as caught:
            client.status()
        self.assertEqual(caught.exception.code, "protocol_error")
        self.assert_closed_by_client()

    def test_a_header_that_is_not_json_closes_the_connection(self):
        self.junk(b"not json")

    def test_a_reply_without_a_kind_closes_the_connection(self):
        self.junk(b'{"id":2}')

    def test_text_after_the_json_closes_the_connection(self):
        self.junk(b'{"id":2,"reply":"done"} x')


    def test_a_reply_with_a_blob_closes_the_connection(self):
        client = self.greet()
        self.gateway.sendall(frame({"id": 2, "reply": "done"}, b"bytes"))
        with self.assertRaises(TransportError) as caught:
            client.remove_port("p_1")
        self.assertEqual(caught.exception.code, "protocol_error")


class TimeoutTests(Setup):
    def test_a_call_that_is_not_answered_closes_the_connection(self):
        client = self.greet(timeout=0.3)
        started = time.monotonic()
        with self.assertRaises(TransportError) as caught:
            client.status()
        elapsed = time.monotonic() - started
        self.assertEqual(caught.exception.code, "client_timeout")
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 5)
        self.read_request()
        self.assert_closed_by_client()
        with self.assertRaises(TransportError) as again:
            client.status()
        self.assertEqual(again.exception.code, "connection_closed")

    def test_an_expect_may_take_its_own_time_on_top(self):
        client = self.greet(timeout=0.2)
        timer = threading.Timer(
            0.6, self.gateway.sendall, [reply(2, "matched", offset=3, mono_ns=9, events_lost=0)]
        )
        timer.start()
        self.addCleanup(timer.join)
        found = client.expect_bytes(port="p_2", pattern=b"OK", timeout_ms=1000)
        self.assertEqual(found, {"offset": 3, "mono_ns": 9, "events_lost": 0})

    def test_next_events_that_finds_nothing_leaves_the_connection_usable(self):
        client = self.greet()
        started = time.monotonic()
        self.assertIsNone(client.next_events(0.2))
        self.assertGreaterEqual(time.monotonic() - started, 0.15)
        self.assertIsNone(client.next_events(0))
        self.gateway.sendall(reply(2, "done"))
        client.remove_port("p_1")

    def test_a_batch_that_arrives_in_pieces_is_not_lost_to_a_timeout(self):
        client = self.greet()
        whole = batch(7, [{"kind": "data", "port": "p_1", "size": 3, "stored": 3}], b"abc")
        self.gateway.sendall(whole[:5])
        self.assertIsNone(client.next_events(0.1))
        self.gateway.sendall(whole[5:20])
        self.assertIsNone(client.next_events(0.1))
        self.gateway.sendall(whole[20:])
        found = client.next_events(5)
        self.assertEqual(found["seq"], 7)
        self.assertEqual(found["events"][0]["data"], b"abc")
        self.gateway.sendall(reply(2, "done"))
        client.remove_port("p_1")


class EventTests(Setup):
    def test_batches_that_arrive_during_a_call_are_kept_for_next_events(self):
        client = self.greet()
        event = {"kind": "data", "port": "p_2", "direction": "rx", "size": 2, "stored": 2}
        self.gateway.sendall(batch(1, [event], b"hi"))
        self.gateway.sendall(batch(2))
        self.gateway.sendall(reply(2, "subscribed", interval_ms=20, next_seq=3))
        started = client.subscribe_traffic(interval_ms=20, ports=["p_2"])
        self.assertEqual(started, {"interval_ms": 20, "next_seq": 3})
        header, _ = self.read_request()
        self.assertEqual(
            (header["op"], header["interval_ms"], header["ports"]),
            ("traffic.subscribe", 20, ["p_2"]),
        )
        first = client.next_events(0)
        self.assertEqual((first["seq"], first["events"][0]["data"]), (1, b"hi"))
        self.assertEqual(client.next_events(0)["seq"], 2)
        self.assertIsNone(client.next_events(0))

    def test_only_the_newest_256_batches_are_kept(self):
        client = self.greet()

        # More than a socket's buffer holds, so the fake gateway writes from
        # a thread of its own while the client reads.
        def flood():
            for seq in range(1, 301):
                self.gateway.sendall(batch(seq))
            self.gateway.sendall(reply(2, "done"))

        writer = threading.Thread(target=flood)
        writer.start()
        try:
            client.unsubscribe_events()
        finally:
            writer.join()
        seen = []
        while True:
            found = client.next_events(0)
            if found is None:
                break
            seen.append(found["seq"])
        self.assertEqual(seen, list(range(45, 301)))

    def test_the_end_of_the_session_is_raised_by_next_events(self):
        client = self.greet()
        self.gateway.sendall(error(0, "unauthenticated", "token revoked"))
        with self.assertRaises(ControlError) as caught:
            client.next_events(5)
        self.assertEqual(caught.exception.code, "unauthenticated")
        with self.assertRaises(TransportError):
            client.next_events(0)

    def test_a_late_answer_is_ignored_by_next_events(self):
        client = self.greet()
        self.gateway.sendall(reply(55, "done"))
        self.gateway.sendall(batch(1))
        self.assertEqual(client.next_events(5)["seq"], 1)


class RequestTests(Setup):
    def test_expect_bytes_puts_the_pattern_in_the_header_and_the_send_in_the_blob(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "matched", offset=6, mono_ns=1, events_lost=0))
        client.expect_bytes(
            port="p_2",
            pattern=b"OK\r\n",
            timeout_ms=2000,
            send_port="p_1",
            send=b"AT\r",
            label="at",
            direction="tx",
        )
        header, blob = self.read_request()
        self.assertEqual(
            header,
            {
                "id": 2,
                "op": "expect.bytes",
                "port": "p_2",
                "pattern": "4f4b0d0a",
                "timeout_ms": 2000,
                "send_port": "p_1",
                "label": "at",
                "direction": "tx",
            },
        )
        self.assertEqual(blob, b"AT\r")

    def test_expect_bytes_leaves_out_what_is_not_given(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "matched", offset=0, mono_ns=1, events_lost=0))
        client.expect_bytes("p_2", b"\x00")
        header, blob = self.read_request()
        self.assertEqual(header, {"id": 2, "op": "expect.bytes", "port": "p_2", "pattern": "00", "timeout_ms": 1000})
        self.assertEqual(blob, b"")

    def test_send_puts_the_bytes_in_the_blob(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        client.send("p_1", bytearray(b"\x00\xff\n"))
        header, blob = self.read_request()
        self.assertEqual((header["op"], header["port"]), ("ports.send", "p_1"))
        self.assertEqual(blob, b"\x00\xff\n")

    def test_the_other_requests(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "created", created="p_1"))
        self.gateway.sendall(reply(3, "created", created="l_1"))
        self.gateway.sendall(
            reply(4, "run", run="r_1", name="n", open=True, tests=0, failures=0, errors=0, skipped=0, duration_ms=0)
        )
        self.gateway.sendall(reply(5, "done"))
        self.gateway.sendall(
            reply(6, "run", run="r_1", name="n", open=False, tests=1, failures=0, errors=0, skipped=0, duration_ms=3)
        )
        self.gateway.sendall(reply(7, "report", xml="<testsuites/>"))
        self.assertEqual(client.create_port("a", kind="loopback"), "p_1")
        self.assertEqual(client.connect_ports("p_1", "p_2", one_way=True), "l_1")
        self.assertTrue(client.begin_run("n")["open"])
        client.record_in_run("check", "passed", message="m", duration_ms=4)
        self.assertEqual(client.end_run()["tests"], 1)
        self.assertEqual(client.report_junit(), "<testsuites/>")
        sent = [self.read_request()[0] for _ in range(6)]
        self.assertEqual(sent[0], {"id": 2, "op": "ports.create", "name": "a", "kind": "loopback"})
        self.assertEqual(sent[1], {"id": 3, "op": "links.connect", "first": "p_1", "second": "p_2", "one_way": True})
        self.assertEqual(sent[2], {"id": 4, "op": "runs.begin", "name": "n"})
        self.assertEqual(
            sent[3],
            {"id": 5, "op": "runs.record", "name": "check", "outcome": "passed", "message": "m", "duration_ms": 4},
        )
        self.assertEqual(sent[4], {"id": 6, "op": "runs.end"})
        self.assertEqual(sent[5], {"id": 7, "op": "report.junit", "run": ""})

    def test_the_reading_requests_and_what_they_return(self):
        client = self.greet()
        port = {
            "id": "p_1",
            "name": "a",
            "path": "",
            "kind": "loopback",
            "state": "open",
            "open": True,
            "bytes_rx": 1,
            "bytes_tx": 2,
        }
        link = {"id": "l_1", "mode": "duplex", "sources": ["p_1"], "targets": ["p_2"], "bytes": 3}
        self.gateway.sendall(reply(2, "port", revision=4, port=port))
        self.gateway.sendall(reply(3, "links", revision=4, links=[link]))
        self.gateway.sendall(reply(4, "link", revision=4, link=link))
        self.gateway.sendall(reply(5, "done"))
        self.assertEqual(client.get_port("p_1"), port)
        self.assertEqual(client.list_links(), [link])
        self.assertEqual(client.get_link("l_1"), link)
        self.assertIsNone(client.ping())
        sent = [self.read_request()[0] for _ in range(4)]
        self.assertEqual(sent[0], {"id": 2, "op": "ports.get", "port": "p_1"})
        self.assertEqual(sent[1], {"id": 3, "op": "links.list"})
        self.assertEqual(sent[2], {"id": 4, "op": "links.get", "link": "l_1"})
        self.assertEqual(sent[3], {"id": 5, "op": "ping"})

    def test_an_empty_list_of_links_is_a_list(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "links", revision=0, links=[]))
        self.assertEqual(client.list_links(), [])

    def test_a_refusal_of_a_reading_request_keeps_the_connection(self):
        client = self.greet()
        self.gateway.sendall(error(2, "not_found", "nothing has that id"))
        self.gateway.sendall(error(3, "invalid_argument", "not an id"))
        self.gateway.sendall(error(4, "forbidden", "not allowed"))
        self.gateway.sendall(reply(5, "done"))
        for call, code in (
            (lambda: client.get_port("p_9"), "not_found"),
            (lambda: client.get_link("nonsense"), "invalid_argument"),
            (client.list_links, "forbidden"),
        ):
            with self.assertRaises(ControlError) as caught:
                call()
            self.assertEqual(caught.exception.code, code)
        client.ping()

    def test_a_port_reply_that_is_not_one_closes_the_connection(self):
        for broken in (
            {"revision": 1},
            {"revision": 1, "port": "p_1"},
            {"port": {}},
        ):
            self.setUp()
            client = self.greet()
            self.gateway.sendall(reply(2, "port", **broken))
            with self.assertRaises(TransportError) as caught:
                client.get_port("p_1")
            self.assertEqual(caught.exception.code, "protocol_error")
            self.assert_closed_by_client()

    def test_a_links_reply_that_is_not_one_closes_the_connection(self):
        for broken in (
            {"revision": 1},
            {"revision": 1, "links": {}},
            {"links": []},
        ):
            self.setUp()
            client = self.greet()
            self.gateway.sendall(reply(2, "links", **broken))
            with self.assertRaises(TransportError) as caught:
                client.list_links()
            self.assertEqual(caught.exception.code, "protocol_error")
            self.assert_closed_by_client()

    def test_the_wrong_reply_to_a_reading_request_is_a_protocol_error(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        with self.assertRaises(TransportError) as caught:
            client.get_link("l_1")
        self.assertEqual(caught.exception.code, "protocol_error")

    def test_disconnect_and_rename_put_the_ids_and_the_name_in_the_header(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "done"))
        self.gateway.sendall(reply(3, "done"))
        self.assertIsNone(client.disconnect_link("l_2"))
        self.assertIsNone(client.rename_port("p_3", "bench"))
        first, first_blob = self.read_request()
        second, second_blob = self.read_request()
        self.assertEqual(first, {"id": 2, "op": "links.disconnect", "link": "l_2"})
        self.assertEqual(second, {"id": 3, "op": "ports.rename", "port": "p_3", "name": "bench"})
        self.assertEqual((first_blob, second_blob), (b"", b""))

    def test_a_refused_disconnect_or_rename_keeps_the_connection(self):
        client = self.greet()
        self.gateway.sendall(error(2, "engine.not_found", "the engine refused the request"))
        self.gateway.sendall(error(3, "engine.already_exists", "the engine refused the request"))
        self.gateway.sendall(error(4, "invalid_argument", "bad id"))
        self.gateway.sendall(error(5, "forbidden", "not allowed"))
        self.gateway.sendall(reply(6, "done"))
        with self.assertRaises(EngineError) as caught:
            client.disconnect_link("l_9")
        self.assertEqual(caught.exception.code, "engine.not_found")
        with self.assertRaises(EngineError) as caught:
            client.rename_port("p_1", "taken")
        self.assertEqual(caught.exception.code, "engine.already_exists")
        with self.assertRaises(ControlError) as caught:
            client.rename_port("COM3", "x")
        self.assertEqual(caught.exception.code, "invalid_argument")
        self.assertNotIsInstance(caught.exception, EngineError)
        with self.assertRaises(ControlError) as caught:
            client.disconnect_link("l_1")
        self.assertEqual(caught.exception.code, "forbidden")
        self.assertIsNone(client.rename_port("p_1", "ok"))

    def test_a_disconnect_or_rename_answered_with_the_wrong_reply_is_a_protocol_error(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "created", created="l_1"))
        with self.assertRaises(TransportError) as caught:
            client.disconnect_link("l_1")
        self.assertEqual(caught.exception.code, "protocol_error")

    def test_the_arguments_of_a_disconnect_and_a_rename_are_text(self):
        client = self.greet()
        for kind, call in (
            (TypeError, lambda: client.disconnect_link(2)),
            (TypeError, lambda: client.disconnect_link(None)),
            (TypeError, lambda: client.rename_port(3, "x")),
            (TypeError, lambda: client.rename_port("p_3", 5)),
            (TypeError, lambda: client.rename_port("p_3", None)),
        ):
            with self.assertRaises(kind):
                call()
        # Nothing was sent, and the connection is as it was.
        self.gateway.sendall(reply(client._last_id + 1, "done"))
        client.rename_port("p_1", "n" * 5000)
        header, _ = self.read_request()
        # A name that is too long is cut as the name of a new port is.
        self.assertEqual(len(header["name"]), 1024)

    def test_the_id_of_a_reading_request_is_text(self):
        client = self.greet()
        with self.assertRaises(TypeError):
            client.get_port(1)
        with self.assertRaises(TypeError):
            client.get_link(None)

    def test_arguments_that_would_end_the_connection_are_refused_here(self):
        client = self.greet()
        problems = [
            (ValueError, lambda: client.expect_bytes("p_1", b"")),
            (ValueError, lambda: client.expect_bytes("p_1", b"x" * 257)),
            (ValueError, lambda: client.expect_bytes("p_1", b"x", send=b"y")),
            (ValueError, lambda: client.expect_bytes("p_1", b"x", direction="up")),
            (ValueError, lambda: client.expect_bytes("p_1", b"x", timeout_ms=-1)),
            (ValueError, lambda: client.expect_bytes("p_1", b"x", timeout_ms=1 << 32)),
            (TypeError, lambda: client.expect_bytes("p_1", "text")),
            (TypeError, lambda: client.send("p_1", "text")),
            (TypeError, lambda: client.send("p_1", 5)),
            (ValueError, lambda: client.send("p_1", b"x" * (1 << 20))),
            (ValueError, lambda: client.subscribe_events(ports=["p_%d" % n for n in range(65)])),
            (TypeError, lambda: client.subscribe_events(ports="p_1")),
            (ValueError, lambda: client.subscribe_traffic(interval_ms=-5)),
            (ValueError, lambda: client.record_in_run("n", "passed", duration_ms=-1)),
            (TypeError, lambda: client.create_port(5)),
        ]
        for kind, call in problems:
            with self.assertRaises(kind):
                call()
        # Nothing was sent, and the connection is as it was.
        self.gateway.sendall(reply(client._last_id + 1, "done"))
        client.remove_port("p_1")
        header, _ = self.read_request()
        self.assertEqual(header["op"], "ports.remove")

    def test_a_text_that_is_too_long_is_cut_not_refused(self):
        client = self.greet()
        self.gateway.sendall(reply(2, "created", created="p_1"))
        client.create_port("n" * 5000)
        header, _ = self.read_request()
        self.assertEqual(len(header["name"]), 1024)

    def test_a_run_name_and_a_check_are_cut_to_what_the_gateway_takes(self):
        # The gateway refuses a run or a check name of more than 128 bytes and
        # a message of more than 512, so the client cuts them (and says so),
        # and a failed check is recorded whatever its text is.
        client = self.greet()
        self.gateway.sendall(
            reply(2, "run", run="r_1", name="x", open=True, tests=0, failures=0, errors=0, skipped=0, duration_ms=0)
        )
        client.begin_run("r" * 500)
        header, _ = self.read_request()
        self.assertEqual(header["op"], "runs.begin")
        self.assertEqual(header["name"], "r" * 125 + "...")

        self.gateway.sendall(reply(3, "done"))
        client.record_in_run("é" * 300, "failed", message="€" * 900, duration_ms=4)
        header, _ = self.read_request()
        self.assertEqual(header["op"], "runs.record")
        for field, limit in (("name", 128), ("message", 512)):
            self.assertLessEqual(len(header[field].encode("utf-8")), limit)
            self.assertTrue(header[field].endswith("..."))
        # Two bytes to a character: 125 bytes for text are 62 characters.
        self.assertEqual(header["name"], "é" * 62 + "...")
        # Three bytes to a character: 509 bytes for text are 169 characters.
        self.assertEqual(header["message"], "€" * 169 + "...")

        # A text that fits is sent as it is, at the limit too.
        self.gateway.sendall(reply(4, "done"))
        client.record_in_run("n" * 128, "passed", message="m" * 512)
        header, _ = self.read_request()
        self.assertEqual(header["name"], "n" * 128)
        self.assertEqual(header["message"], "m" * 512)


class ConnectArgumentTests(unittest.TestCase):
    def test_bad_arguments_are_refused_before_anything_is_opened(self):
        for arguments in (
            {"instance": "a b"},
            {"instance": "x" * 33},
            {"token": GOOD_TOKEN, "token_file": "f"},
            {"timeout": 0},
            {"timeout": -1},
            {"token": ""},
            {"token": "x" * 200},
            {"token": "vsst1_" + "a" * 13 + "_" + "a" * 52},
            # Over TCP a token is needed, and the port is a port.
            {"loopback_port": 5000},
            {"loopback_port": 5000, "token": None},
            {"loopback_port": 0, "token": GOOD_TOKEN},
            {"loopback_port": 65536, "token": GOOD_TOKEN},
            {"loopback_port": -1, "token": GOOD_TOKEN},
            {"loopback_port": "5000", "token": GOOD_TOKEN},
            {"loopback_port": 5000.0, "token": GOOD_TOKEN},
            {"loopback_port": True, "token": GOOD_TOKEN},
            {"loopback_port": 5000, "token": GOOD_TOKEN, "instance": "other"},
        ):
            with self.assertRaises(ValueError, msg=arguments) as caught:
                Client.connect(**arguments)
            token = arguments.get("token")
            if token:
                self.assertNotIn(token, str(caught.exception))


class LoopbackPrefaceTests(unittest.TestCase):
    """The client over TCP, against a server that this test plays: a plain
    socket on 127.0.0.1.  No program of the project is started."""

    def setUp(self):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.addCleanup(self.server.close)
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.server.settimeout(5)
        self.port = self.server.getsockname()[1]

    def serve_one(self, answer, seen):
        """Accepts one connection and reads the preface, and then the first
        frame; notes both in `seen`, answers and keeps the connection open
        until the client closes it."""
        try:
            peer, _address = self.server.accept()
        except OSError as error:
            seen["error"] = error
            return
        with peer:
            peer.settimeout(5)
            received = b""
            reader = FrameReader()
            try:
                while len(received) < 8:
                    chunk = peer.recv(8 - len(received))
                    if not chunk:
                        return
                    received += chunk
                seen["preface"] = received
                request = None
                while request is None:
                    chunk = peer.recv(4096)
                    if not chunk:
                        return
                    reader.feed(chunk)
                    request = reader.next()
                seen["request"] = json.loads(request.header.decode("utf-8"))
                seen["left_over"] = reader.buffered
                peer.sendall(reply(1, "challenge", challenge="05" * 32))
                request = None
                while request is None:
                    chunk = peer.recv(4096)
                    if not chunk:
                        return
                    reader.feed(chunk)
                    request = reader.next()
                seen["proof"] = json.loads(request.header.decode("utf-8"))
                peer.sendall(answer)
                # What comes after the hello is answered `done`, as the
                # gateway answers `session.close`, until the client closes
                # the connection.
                seen["later"] = []
                while True:
                    chunk = peer.recv(4096)
                    if not chunk:
                        break
                    reader.feed(chunk)
                    later = reader.next()
                    while later is not None:
                        header = json.loads(later.header.decode("utf-8"))
                        seen["later"].append(header["op"])
                        peer.sendall(reply(header["id"], "done"))
                        later = reader.next()
            except OSError as error:
                seen["error"] = error

    def start_server(self, answer):
        seen = {}
        thread = threading.Thread(target=self.serve_one, args=(answer, seen), daemon=True)
        thread.start()
        return seen, thread

    def test_the_server_sees_the_preface_and_then_a_frame_and_nothing_else(self):
        seen, thread = self.start_server(reply(2, "hello", **HELLO))
        token = "vsst2_" + "a" * 13 + "_" + "a" * 52
        client = Client.connect(loopback_port=self.port, token=token, timeout=5.0)
        client.close()
        thread.join(10)
        self.assertNotIn("error", seen)
        # `VSSCTL`, a 0 and the major version of the API, and then the hello.
        self.assertEqual(seen["preface"], b"VSSCTL\x00\x01")
        self.assertEqual(seen["request"]["op"], "hello")
        self.assertEqual(seen["request"]["id"], 1)
        self.assertEqual(seen["request"]["token_id"], "a" * 13)
        place = "loopback:%d" % self.port
        wanted = _token.answer_challenge("a" * 13, "a" * 52, place, b"\x05" * 32).hex()
        self.assertEqual(seen["proof"], {"id": 2, "op": "hello.prove", "signature": wanted})
        self.assertNotIn("a" * 52, repr(seen))
        self.assertEqual(seen["left_over"], 0)
        self.assertEqual(client.hello["principal"], "local:1000")
        # Closing asked the gateway to end the session, over TCP as well.
        self.assertEqual(seen["later"], ["session.close"])

    def test_a_token_is_not_in_the_error_of_a_refused_hello(self):
        seen, thread = self.start_server(error(2, "unauthenticated", "not authenticated"))
        token = "vsst2_" + "b" * 13 + "_" + "b" * 52
        with self.assertRaises(ControlError) as caught:
            Client.connect(loopback_port=self.port, token=token, timeout=5.0)
        thread.join(10)
        self.assertEqual(caught.exception.code, "unauthenticated")
        self.assertNotIn(token, str(caught.exception) + repr(caught.exception))
        self.assertEqual(seen["preface"], b"VSSCTL\x00\x01")

    def test_the_connection_is_always_to_127_0_0_1(self):
        connected = []
        real = socket.socket.connect

        def spy(sock, address):
            connected.append(address)
            return real(sock, address)

        _seen, thread = self.start_server(reply(2, "hello", **HELLO))
        with unittest.mock.patch.object(socket.socket, "connect", spy):
            Client.connect(loopback_port=self.port, token=GOOD_TOKEN, timeout=5.0).close()
        thread.join(10)
        self.assertEqual(connected, [("127.0.0.1", self.port)])


class SocketTransportTests(unittest.TestCase):
    def setUp(self):
        self.far, near = socket.socketpair()
        self.addCleanup(self.far.close)
        self.transport = SocketTransport(near)
        self.addCleanup(self.transport.close)

    def test_a_read_times_out_and_can_be_tried_again(self):
        started = time.monotonic()
        with self.assertRaises(TimeoutError):
            self.transport.recv_some(100, time.monotonic() + 0.2)
        self.assertGreaterEqual(time.monotonic() - started, 0.15)
        self.assertLess(time.monotonic() - started, 5)
        self.far.sendall(b"hello")
        self.assertEqual(self.transport.recv_some(100, time.monotonic() + 5), b"hello")

    def test_what_has_arrived_is_taken_even_when_time_is_up(self):
        self.far.sendall(b"abc")
        # Data crosses the pair a moment later on some systems.
        deadline = time.monotonic() + 5
        data = b""
        while not data and time.monotonic() < deadline:
            try:
                data = self.transport.recv_some(10, time.monotonic() - 1)
            except TimeoutError:
                # Nothing has crossed yet; the loop tries again until the
                # deadline.
                pass
        self.assertEqual(data, b"abc")

    def test_end_of_stream_is_an_empty_read(self):
        self.far.close()
        self.assertEqual(self.transport.recv_some(10, time.monotonic() + 5), b"")

    def test_a_write_that_cannot_finish_times_out(self):
        started = time.monotonic()
        deadline = started + 0.5
        with self.assertRaises(TimeoutError):
            # More than any socket buffer holds, and nobody reads.  Several
            # writes: one system accepts a single large write whole.
            for _ in range(500):
                self.transport.send_all(b"x" * (1 << 20), deadline)
        self.assertGreaterEqual(time.monotonic() - started, 0.4)
        self.assertLess(time.monotonic() - started, 10)

    def test_a_write_arrives_whole(self):
        self.transport.send_all(b"abc" * 1000, time.monotonic() + 5)
        data = b""
        while len(data) < 3000:
            data += self.far.recv(4096)
        self.assertEqual(data, b"abc" * 1000)


@unittest.skipUnless(os.name == "nt", "named pipes are Windows only")
class PipeTransportTests(unittest.TestCase):
    """The overlapped calls, against a pipe made here."""

    def setUp(self):
        import ctypes
        import secrets
        import ctypes.wintypes

        from vss_control import _win32

        self.ctypes = ctypes
        self.w = _win32
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateNamedPipeW.restype = ctypes.c_void_p
        kernel.CreateNamedPipeW.argtypes = [
            ctypes.wintypes.LPCWSTR,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.DWORD,
            ctypes.c_void_p,
        ]
        kernel.WriteFile.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.wintypes.DWORD, ctypes.POINTER(ctypes.wintypes.DWORD), ctypes.c_void_p]
        kernel.ReadFile.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.wintypes.DWORD, ctypes.POINTER(ctypes.wintypes.DWORD), ctypes.c_void_p]
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        self.kernel = kernel
        self.wintypes = ctypes.wintypes
        self.name = "\\\\.\\pipe\\vsspy-test-%s" % secrets.token_hex(6)
        # Small buffers, so that a write that nobody reads cannot finish.
        server = kernel.CreateNamedPipeW(self.name, 3, 0, 1, 4096, 4096, 0, None)
        self.assertTrue(server, "CreateNamedPipeW failed")
        self.server = server
        client = _transport.open_pipe_handle(self.name, time.monotonic() + 5)
        self.transport = _transport.PipeTransport(client)
        self.addCleanup(self.transport.close)
        self.addCleanup(self.close_server)

    def close_server(self):
        if self.server:
            self.kernel.CloseHandle(self.server)
            self.server = None

    def server_write(self, data):
        done = self.wintypes.DWORD(0)
        ok = self.kernel.WriteFile(self.server, data, len(data), self.ctypes.byref(done), None)
        self.assertTrue(ok)

    def server_read(self, size):
        buffer = self.ctypes.create_string_buffer(size)
        done = self.wintypes.DWORD(0)
        ok = self.kernel.ReadFile(self.server, buffer, size, self.ctypes.byref(done), None)
        self.assertTrue(ok)
        return buffer.raw[: done.value]

    def test_a_read_times_out_and_can_be_tried_again(self):
        for _ in range(3):
            started = time.monotonic()
            with self.assertRaises(TimeoutError):
                self.transport.recv_some(100, time.monotonic() + 0.2)
            elapsed = time.monotonic() - started
            self.assertGreaterEqual(elapsed, 0.15)
            self.assertLess(elapsed, 5)
        self.server_write(b"hello")
        self.assertEqual(self.transport.recv_some(100, time.monotonic() + 5), b"hello")
        self.server_write(b"again")
        self.assertEqual(self.transport.recv_some(100, time.monotonic() + 5), b"again")

    def test_what_has_arrived_is_taken_even_when_time_is_up(self):
        self.server_write(b"abc")
        self.assertEqual(self.transport.recv_some(10, time.monotonic() - 1), b"abc")

    def test_a_read_without_time_returns_at_once(self):
        started = time.monotonic()
        with self.assertRaises(TimeoutError):
            self.transport.recv_some(10, time.monotonic())
        self.assertLess(time.monotonic() - started, 2)

    def test_end_of_stream_is_an_empty_read(self):
        self.close_server()
        self.assertEqual(self.transport.recv_some(10, time.monotonic() + 5), b"")

    def test_a_write_arrives_whole(self):
        self.transport.send_all(b"hello", time.monotonic() + 5)
        self.assertEqual(self.server_read(100), b"hello")

    def test_a_write_that_nobody_reads_times_out(self):
        started = time.monotonic()
        with self.assertRaises(TimeoutError):
            self.transport.send_all(b"x" * (1 << 20), time.monotonic() + 0.3)
        elapsed = time.monotonic() - started
        self.assertGreaterEqual(elapsed, 0.25)
        self.assertLess(elapsed, 5)

    def test_a_write_to_a_pipe_that_is_gone_is_an_error(self):
        self.close_server()
        with self.assertRaises(OSError):
            self.transport.send_all(b"hello", time.monotonic() + 5)

    def test_closing_twice_is_fine(self):
        self.transport.close()
        self.transport.close()

    def test_a_pipe_that_does_not_exist_is_not_running(self):
        with self.assertRaises(TransportError) as caught:
            _transport.open_pipe_handle("\\\\.\\pipe\\vsspy-nothing-here", time.monotonic() + 1)
        self.assertEqual(caught.exception.code, "not_running")


if __name__ == "__main__":
    unittest.main()
