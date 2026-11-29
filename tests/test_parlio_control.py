"""
Tests of ParlioControl.cpp against a simulated parlioSDR control port (stdlib only).

    cd <COHIRADIAStreamer> && python3 -m unittest discover -s tests -v

The fake behaves like the control server of the parlioSDR firmware (main.c): "mode" answers the
current mode, "mode duc|raw" switches (raw after an optional delay), answers with the mode that
is active afterwards and ends the data connection; a plain smiSDR answers nothing.
"""
import os
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


class FakeControl:
    def __init__(self, parlio=True, mode="raw", raw_delay=0.0, refuse_duc=False, garbage=False):
        self.parlio, self.mode, self.raw_delay = parlio, mode, raw_delay
        self.refuse_duc, self.garbage = refuse_duc, garbage
        self.commands, self.queries = [], []
        self._stop = False
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", 0))
        self.srv.listen(8)
        self.srv.settimeout(0.2)
        self.port = self.srv.getsockname()[1]
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self):
        while not self._stop:
            try:
                conn, _ = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            with conn:
                conn.settimeout(1.0)
                try:
                    text = conn.recv(256).decode("ascii", "replace")
                except OSError:
                    text = ""
                reply = self._handle(text)
                if reply:
                    try:
                        conn.sendall(reply.encode())
                    except OSError:
                        pass

    def _handle(self, text):
        cmd = text.strip().lower()
        if cmd == "mode":
            self.queries.append(text)
        else:
            self.commands.append(text)
        if self.garbage:
            return "was ist das\n"
        if not self.parlio:
            return ""
        if cmd == "mode":
            return "mode %s\n" % self.mode
        if cmd.startswith("mode"):
            wanted = cmd[4:].strip()
            if self.refuse_duc and wanted == "duc":
                return "mode %s\n" % self.mode
            if wanted in ("duc", "raw") and wanted != self.mode:
                if wanted == "raw":
                    time.sleep(self.raw_delay)
                self.mode = wanted
            return "mode %s\n" % self.mode
        return ""

    def close(self):
        self._stop = True
        self.srv.close()


class ParlioControlTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp(prefix="parlio_ctl_")
        cls.exe = os.path.join(cls.dir, "parlio_ctl_test")
        compiler = shutil.which("g++") or shutil.which("c++")
        if not compiler:
            raise unittest.SkipTest("no C++ compiler")
        result = subprocess.run(
            [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O2", "-o", cls.exe,
             os.path.join(HERE, "parlio_ctl_test.cpp"), os.path.join(ROOT, "ParlioControl.cpp")],
            capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(result.stderr)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, True)

    def run_case(self, engine, choice, port=None, **fake_args):
        fake = FakeControl(**fake_args)
        self.addCleanup(fake.close)
        started = time.monotonic()
        out = subprocess.run([self.exe, "127.0.0.1", str(port or fake.port), engine, choice],
                             capture_output=True, text=True, timeout=20).stdout.strip()
        return fake, out, time.monotonic() - started

    # ---- I/Q engine ----------------------------------------------------------------
    def test_iq_auto_switches_the_esp32_to_soft_duc(self):
        fake, out, _ = self.run_case("iq", "auto", mode="raw")
        self.assertEqual(out, "ok soft=1 before=raw")
        self.assertEqual(fake.commands, ["mode duc\n"])
        self.assertEqual(fake.mode, "duc")

    def test_iq_auto_leaves_a_device_that_is_in_duc_mode_alone(self):
        fake, out, _ = self.run_case("iq", "auto", mode="duc")
        self.assertEqual(out, "ok soft=1 before=duc")
        self.assertEqual(fake.commands, [])
        self.assertEqual(len(fake.queries), 1)

    def test_iq_fpga_keeps_raw_mode(self):
        fake, out, _ = self.run_case("iq", "fpga", mode="raw")
        self.assertEqual(out, "ok soft=0 before=raw")
        self.assertEqual(fake.commands, [])

    def test_iq_fpga_ends_a_soft_duc_session(self):
        fake, out, _ = self.run_case("iq", "fpga", mode="duc")
        self.assertEqual(out, "ok soft=0 before=duc")
        self.assertEqual(fake.commands, ["mode raw\n"])
        self.assertEqual(fake.mode, "raw")

    def test_iq_on_a_plain_smisdr_is_unchanged(self):
        for choice in ("auto", "fpga"):
            fake, out, elapsed = self.run_case("iq", choice, parlio=False)
            self.assertEqual(out, "ok soft=0 before=none", choice)
            self.assertEqual(fake.commands, [], choice)
            self.assertLess(elapsed, 1.5)

    def test_iq_soft_needs_a_device_with_modes(self):
        fake, out, _ = self.run_case("iq", "soft", parlio=False)
        self.assertTrue(out.startswith("error:"), out)
        self.assertIn("'mode'", out)
        self.assertEqual(fake.commands, [])

    def test_iq_soft_switches_like_auto(self):
        fake, out, _ = self.run_case("iq", "soft", mode="raw")
        self.assertEqual(out, "ok soft=1 before=raw")
        self.assertEqual(fake.mode, "duc")

    # ---- RF engines -------------------------------------------------------------------
    def test_rf_samples_need_raw_mode(self):
        fake, out, _ = self.run_case("rf", "auto", mode="duc")
        self.assertEqual(out, "ok soft=0 before=duc")
        self.assertEqual(fake.commands, ["mode raw\n"])
        self.assertEqual(fake.mode, "raw")

    def test_rf_in_raw_mode_and_on_plain_devices_sends_nothing(self):
        fake, out, _ = self.run_case("rf", "auto", mode="raw")
        self.assertEqual((out, fake.commands), ("ok soft=0 before=raw", []))
        fake, out, _ = self.run_case("rf", "auto", parlio=False)
        self.assertEqual((out, fake.commands), ("ok soft=0 before=none", []))

    def test_rf_waits_for_the_slow_switch_to_raw(self):
        fake, out, elapsed = self.run_case("rf", "auto", mode="duc", raw_delay=1.0)
        self.assertEqual(out, "ok soft=0 before=duc")
        self.assertGreater(elapsed, 0.9)
        self.assertEqual(fake.mode, "raw")

    # ---- failures ------------------------------------------------------------------------
    def test_no_control_port_is_tolerated_unless_soft_is_demanded(self):
        # nothing listens on this port (devices without control port, e.g. fl2k via socat)
        s = socket.socket(); s.bind(("127.0.0.1", 0)); dead = s.getsockname()[1]; s.close()
        _, out, _ = self.run_case("iq", "auto", port=dead)
        self.assertEqual(out, "ok soft=0 before=none")
        _, out, _ = self.run_case("rf", "auto", port=dead)
        self.assertEqual(out, "ok soft=0 before=none")
        _, out, _ = self.run_case("iq", "soft", port=dead)
        self.assertTrue(out.startswith("error:") and "nicht erreichbar" in out, out)

    def test_a_device_that_does_not_switch_is_reported(self):
        fake, out, _ = self.run_case("iq", "auto", mode="raw", refuse_duc=True)
        self.assertTrue(out.startswith("error:") and "'duc'" in out, out)

    def test_unintelligible_answers_count_as_no_modes(self):
        fake, out, _ = self.run_case("iq", "auto", garbage=True)
        self.assertEqual(out, "ok soft=0 before=none")


if __name__ == "__main__":
    unittest.main(verbosity=2)
