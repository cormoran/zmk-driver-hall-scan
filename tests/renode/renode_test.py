#!/usr/bin/env python3
"""Hardware-free functional test: boot this module's firmware as a wired split
pair in Renode and exercise its own custom Studio RPC over the central's
emulated USB CDC, including synthetic readings from the peripheral.

Run by `west zmk-renode-test tests/renode --mode wired-split --elf <CENTRAL>
--peripheral-elf <PERIPHERAL>`, which sets the `ZMK_RENODE_*` env contract (see
zmk-west-commands' docs/renode-testing.md, "Module-test env contract"):
  ZMK_RENODE_MODE           = wired-split
  ZMK_RENODE_ELF            = the split CENTRAL ELF
  ZMK_RENODE_PERIPHERAL_ELF = the split PERIPHERAL ELF
  ZMK_RENODE_STORAGE_ADDR / _SIZE = the central's NVS storage_partition overrides
and puts `renode_harness` (zmk-west-commands' scripts/lib/renode) on PYTHONPATH.

(Named `renode_test.py`, not `test_renode.py`, so it stays out of
`python3 -m unittest`'s `test*.py` auto-discovery -- it needs real ELFs.)
"""

from __future__ import annotations

import os
import subprocess
import sys
import time
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

# renode_harness comes from the zmk-west-commands checkout the command puts on
# PYTHONPATH. Support running this file directly too by falling back to
# conventional relative locations: first the zmk-west-commands west dependency
# this repo has (west/west-dependency/west-test-dependency.yml -- nicer than
# requiring a sibling checkout, since `west update` already fetches it), then a
# sibling `zmk-west-commands` checkout next to this repo.
try:
    import renode_harness
except ImportError:  # pragma: no cover - convenience fallback for local dev
    fallback_candidates = [
        REPO_ROOT / "dependencies" / "zmk-west-commands" / "scripts" / "lib" / "renode",
        REPO_ROOT.parent / "zmk-west-commands" / "scripts" / "lib" / "renode",
    ]
    for fallback in fallback_candidates:
        if fallback.is_dir():
            sys.path.insert(0, str(fallback))
            import renode_harness

            break
    else:
        raise


SUBSYSTEM_IDENTIFIER = "cormoran__hall"
# This test build registers exactly one custom subsystem, so its index is
# deterministically 0.
KNOWN_SUBSYSTEM_INDEX = 0
# Always out of range regardless of how many custom subsystems a given module
# registers -- used to exercise the fast-path dispatch (see
# test_custom_rpc_invalid_index_dispatch).
INVALID_SUBSYSTEM_INDEX = 99

# attach_dual_cdc_bridge's default bridge name -> monitor object prefix.
BRIDGE_NAME = "bridge"


def _mon_is_true(mon, command: str) -> bool:
    return "True" in mon.execute(command, settle=0.3)


class RenodeWiredSplitModuleTests(unittest.TestCase):
    """Boots the module's own wired-split pair once for the whole class (boot is
    the slow part) and exercises the custom subsystem over the central's USB
    CDC. (The wired split link itself is covered by the action's built-in
    smoke; see the note near the bottom of this class about the split relay.)"""

    renode_path: str
    studio_pb2 = None
    hall_pb2 = None

    @classmethod
    def setUpClass(cls):
        cls.renode_path = renode_harness.find_or_install_renode()
        if cls.renode_path is None:
            raise unittest.SkipTest(
                "Renode is not installed and could not be auto-installed"
            )

        # Env contract (see docs/renode-testing.md "Module-test env contract").
        mode = os.environ.get("ZMK_RENODE_MODE", "wired-split")
        if mode != "wired-split":
            raise unittest.SkipTest(
                f"ZMK_RENODE_MODE={mode!r}: the Hall Renode test targets "
                "wired-split mode -- run `west zmk-renode-test tests/renode "
                "--mode wired-split --elf build/usb_wired_central/zephyr/zmk.elf "
                "--peripheral-elf build/usb_wired_peripheral/zephyr/zmk.elf`"
            )

        central_env = os.environ.get("ZMK_RENODE_ELF")
        peripheral_env = os.environ.get("ZMK_RENODE_PERIPHERAL_ELF")
        if not central_env or not peripheral_env:
            raise unittest.SkipTest(
                "ZMK_RENODE_ELF / ZMK_RENODE_PERIPHERAL_ELF not set -- build the "
                "wired-split pair first (see README.md)"
            )
        cls.central_elf = Path(central_env)
        cls.peripheral_elf = Path(peripheral_env)
        for elf in (cls.central_elf, cls.peripheral_elf):
            if not elf.is_file():
                raise unittest.SkipTest(f"ELF does not exist: {elf}")

        storage_addr = int(
            os.environ.get("ZMK_RENODE_STORAGE_ADDR")
            or hex(renode_harness.STORAGE_ADDR_DEFAULT),
            0,
        )
        storage_size = int(
            os.environ.get("ZMK_RENODE_STORAGE_SIZE")
            or hex(renode_harness.STORAGE_SIZE_DEFAULT),
            0,
        )

        # Core zmk.studio.* messages (Request/Response envelope, core.proto,
        # custom.proto for the generic custom-subsystem envelope).
        messages = Path(
            subprocess.check_output(
                ["west", "list", "zmk-studio-messages", "-f", "{abspath}"],
                text=True,
                cwd=REPO_ROOT,
            ).strip()
        )
        studio_proto_dir = messages / "proto" / "zmk"
        cls.studio_pb2 = renode_harness.load_studio_pb2(studio_proto_dir)

        # This module's own proto (package cormoran.hall) -- protoc
        out_dir = renode_harness.compile_protos(
            [REPO_ROOT / "proto" / "cormoran" / "hall" / "hall.proto"],
            include_dirs=[REPO_ROOT / "proto"],
        )
        sys.path.insert(0, str(out_dir))
        import cormoran.hall.hall_pb2 as hall_pb2  # type: ignore

        cls.hall_pb2 = hall_pb2

        # Boot the pair and attach the DualCdcAcmBridge USB host to reach the
        # central's Studio CDC (the same steps run_usb_wired_smoke uses).
        import random

        cls.port_base = random.randint(26000, 40000)
        (
            cls.session,
            cls.central_console,
            cls.peripheral_console,
        ) = renode_harness.boot_usb_wired_split(
            cls.renode_path,
            central_elf=cls.central_elf,
            peripheral_elf=cls.peripheral_elf,
            storage_addr=storage_addr,
            storage_size=storage_size,
            port_base=cls.port_base,
        )
        cls.addClassCleanup(cls.session.stop)
        cls.addClassCleanup(cls.central_console.close)
        cls.addClassCleanup(cls.peripheral_console.close)

        banner = renode_harness.wait_for_text(
            cls.central_console._sock, "Welcome to ZMK", timeout=20
        )
        if "Welcome to ZMK" not in banner:
            raise AssertionError(
                f"central never saw the ZMK boot banner on uart0; got:\n{banner}"
            )

        # Let the guest finish USB bring-up before the host attaches (a SETUP
        # fired before the guest's INTEN is set is silently lost).
        settle_deadline = time.monotonic() + 8.0
        while time.monotonic() < settle_deadline:
            renode_harness.drain_text(cls.central_console._sock, timeout=0.5)

        cdc0, cdc1 = renode_harness.attach_dual_cdc_bridge(
            cls.session, cls.port_base + 4, cls.port_base + 5
        )
        cls.addClassCleanup(cdc0.close)
        cls.addClassCleanup(cdc1.close)

        mon = cls.session.mon
        wiring_deadline = time.monotonic() + 30.0
        while time.monotonic() < wiring_deadline:
            if _mon_is_true(mon, f"sysbus.{BRIDGE_NAME}_cdc0 IsWired"):
                break
        else:
            raise AssertionError(
                f"USB enumeration never wired the first CDC channel "
                f"(no sysbus.{BRIDGE_NAME}_cdc0 IsWired within 30s)"
            )
        # Console stays on uart0 here, so USB is normally a single Studio CDC;
        # auto-detect anyway (a build that also put console on USB would
        # enumerate console first, Studio second).
        dual_cdc = _mon_is_true(mon, f"sysbus.{BRIDGE_NAME}_cdc1 IsWired")
        time.sleep(2.0)
        cls.studio = cdc1 if dual_cdc else cdc0

    def _send_call(self, subsystem_index: int, payload: bytes, request_id: int = 1):
        req = self.studio_pb2.Request()
        req.request_id = request_id
        req.custom.call.subsystem_index = subsystem_index
        req.custom.call.payload = payload
        self.studio.send(req.SerializeToString())

    def _read_response(self, timeout: float = 10.0):
        resp_bytes = self.studio.read_frame(timeout=timeout)
        self.assertIsNotNone(resp_bytes, "no Studio RPC response frame (timeout)")
        resp = self.studio_pb2.Response()
        resp.ParseFromString(resp_bytes)
        return resp

    # -- Affirmative proof the custom-subsystem envelope works ---------------

    def test_custom_rpc_invalid_index_dispatch(self):
        """`custom.call` to a subsystem index that doesn't exist proves the
        whole custom-subsystem envelope round-trips correctly end to end
        (Request.custom oneof selection, CallRequest field encoding,
        subsystem-count/index validation, meta.simple_error response) -- the
        fast, callback-free path."""
        self._send_call(INVALID_SUBSYSTEM_INDEX, b"", request_id=7)
        resp = self._read_response()
        self.assertEqual(resp.WhichOneof("type"), "request_response")
        self.assertEqual(resp.request_response.request_id, 7)
        self.assertEqual(resp.request_response.WhichOneof("subsystem"), "meta")
        self.assertEqual(
            resp.request_response.meta.WhichOneof("response_type"), "simple_error"
        )
        # zmk.meta.ErrorConditions.RPC_NOT_FOUND == 2
        self.assertEqual(resp.request_response.meta.simple_error, 2)

    # -- The real thing: this module's own custom RPC, over USB --------------

    def call(self, *, error=False, **kwargs):
        request = self.hall_pb2.Request(**kwargs)
        self._send_call(KNOWN_SUBSYSTEM_INDEX, request.SerializeToString())
        for _ in range(16):
            response = self._read_response()
            if response.HasField("request_response"):
                self.assertTrue(response.request_response.custom.HasField("call"))
                reply = self.hall_pb2.Response.FromString(
                    response.request_response.custom.call.payload
                )
                case = "error" if error else request.WhichOneof("request_type")
                self.assertEqual(reply.WhichOneof("response_type"), case)
                return getattr(reply, case)
        self.fail("missing Hall response")

    def test_extra_binding(self):
        def behaviors(**args):
            req = self.studio_pb2.Request(request_id=42, behaviors=args)
            self.studio.send(req.SerializeToString())
            return self._read_response().request_response.behaviors

        for local_id in behaviors(list_all_behaviors=True).list_all_behaviors.behaviors:
            detail = behaviors(get_behavior_details=dict(behavior_id=local_id))
            if detail.get_behavior_details.display_name == "Key Press":
                break
        else:
            self.fail("missing Key Press behavior")
        extra = dict(
            behavior_id=local_id, threshold=12, param1=0x70004, exclusive_ms=250
        )
        try:
            result = self.call(set=dict(key=1, extra=extra, polarity=2)).thresholds
            self.assertFalse(result.primary_overridden)
            self.assertEqual(result.polarity, 2)
            self.assertEqual(result.extra.behavior_id, local_id)
            self.assertEqual(result.extra.param1, 0x70004)
            # Values that would wrap to an otherwise valid binding must fail.
            for field, value in (
                ("behavior_id", local_id + 65536),
                ("threshold", 256 + 12),
                ("exclusive_ms", 256 + 10),
            ):
                with self.subTest(field=field):
                    invalid = dict(key=1, extra={**extra, field: value})
                    self.assertEqual(self.call(error=True, set=invalid).code, -22)
            self.assertEqual(self.call(get=dict(key=1)).thresholds, result)
            self.assertEqual(result.extra.exclusive_ms, 250)
            self.assertEqual(
                self.call(
                    error=True, set=dict(key=1, extra={**extra, "exclusive_ms": 251})
                ).code,
                -22,
            )
            self.assertEqual(self.call(error=True, set=dict(primary=12)).code, -17)
            self.call(set=dict(primary=10))
            result = self.call(get=dict(key=1)).thresholds
            self.assertEqual((result.primary, result.extra.threshold), (10, 12))
            self.call(set=dict(key=2, primary=32))
            self.call(clear=dict(key=1))
            self.assertFalse(self.call(get=dict(key=1)).thresholds.HasField("extra"))
            self.assertEqual(self.call(get=dict(key=2)).thresholds.primary, 32)
        finally:
            self.call(clear=dict(key=1))
            self.call(clear=dict(key=2))
            self.call(set=dict(primary=25))

    def test_thresholds(self):
        self.assertEqual(self.call(get={}).thresholds.primary, 25)
        reply = self.call(set=dict(key=41, primary=32))
        self.assertTrue(reply.thresholds.overridden)
        self.assertEqual(
            self.call(set=dict(primary=90, polarity=1)).thresholds.primary, 90
        )
        self.assertEqual(self.call(get=dict(key=41)).thresholds.primary, 32)
        reply = self.call(clear=dict(key=41))
        self.assertFalse(reply.thresholds.overridden)
        self.assertEqual(reply.thresholds.primary, 90)
        self.assertEqual(reply.thresholds.global_polarity, 1)
        self.assertEqual(reply.thresholds.polarity, 0)
        self.call(set=dict(primary=25))

    def test_tuning(self):
        old = self.call(get_tuning={}).tuning
        params = dict(
            filter=3,
            stroke_um=3500,
            top=5,
            bottom=10,
            hysteresis=4,
            curve25=10,
            curve50=35,
            curve75=67,
            press=2,
            release=5,
        )
        try:
            saved = self.call(set_tuning=dict(tuning=params))
            self.assertFalse(saved.overridden)
            self.assertEqual(saved.tuning, self.hall_pb2.Tuning(**params))
            for key in (1, 40, 41, 80):
                inherited = self.call(get_tuning=dict(key=key))
                self.assertFalse(inherited.overridden)
                self.assertEqual(inherited.tuning, saved.tuning)
                disabled = self.call(set_tuning=dict(key=key, tuning={}))
                self.assertTrue(disabled.overridden)
                self.assertEqual(disabled.tuning.press, 0)
                self.assertEqual(disabled.tuning.stroke_um, 3500)

            # An unrelated threshold edit does not clear a tuning override.
            self.call(set=dict(key=41, primary=28))
            self.call(clear=dict(key=41))
            self.assertTrue(self.call(get_tuning=dict(key=41)).overridden)
            self.call(set_tuning=dict(key=80, tuning=dict(press=15, release=1)))
            self.call(set_tuning=dict(tuning={**params, "press": 8}))
            per_key = self.call(get_tuning=dict(key=80)).tuning
            self.assertEqual((per_key.press, per_key.release), (15, 1))
            self.assertEqual(self.call(get_tuning=dict(key=1)).tuning.press, 0)
            cleared = self.call(set_tuning=dict(key=80))
            self.assertFalse(cleared.overridden)
            self.assertEqual(cleared.tuning.press, 8)
            for field, value in (
                ("curve25", 0),
                ("curve50", 67),
                ("curve75", 100),
                ("stroke_um", 65536),
                ("filter", 256),
                ("hysteresis", 0),
                ("top", 31),
                ("bottom", 31),
                ("press", 0),
                ("release", 16),
            ):
                with self.subTest(field=field, value=value):
                    bad = dict(tuning={**params, field: value})
                    self.assertEqual(self.call(error=True, set_tuning=bad).code, -22)
            self.assertEqual(self.call(get_tuning={}).tuning.press, 8)
        finally:
            for key in (1, 40, 41, 80):
                self.call(set_tuning=dict(key=key))
            self.call(set_tuning=dict(tuning=old))

    def test_invalid_requests(self):
        for fields in (
            {"start_calibration": {"first_key": 2}},
            {"start_calibration": {"first_key": 41, "key": 1}},
            {"set_calibration": dict(key=41, count=1, endpoints=b"x", token=1)},
            {"set_calibration": dict(key=42, count=1, endpoints=b"xy", token=1)},
            {"save_calibration": {"first_key": 0}},
            {"cancel_calibration": {"first_key": 81}},
            {},
            {"get": {"key": 256}},
            {"clear": {"key": 257}},
            {"set": {"key": 1, "primary": 281}},
            {"set": {"key": 1, "primary": 25, "polarity": 257}},
            {"start_calibration": {"first_key": 257}},
            {"stream": {"enabled": True, "interval_ms": 306}},
            {"get_tuning": {"key": 256}},
            {"get_tuning": {"key": 81}},
            {"set_tuning": {"key": 81}},
            {"set_tuning": {"key": 1, "tuning": {"press": 1, "release": 0}}},
            {"set_tuning": {}},
            {"set": {"primary": 40, "key": 1, "extra": {"threshold": 40}}},
            {"clear": {}},
            {"stream": {"enabled": True, "floor": 101}},
            {"stream": {"enabled": True, "interval_ms": 24}},
            {"stream": {"enabled": True, "interval_ms": 251}},
        ):
            with self.subTest(fields=fields):
                self.assertEqual(self.call(error=True, **fields).code, -22)

    def test_wired_diagnostics(self):
        self.call(
            set_calibration=dict(
                key=41, count=1, endpoints=bytes([62, 187]), token=0xFEDCBA98
            )
        )
        self.call(start_calibration=dict(first_key=41, key=41))
        self.call(diagnostics=dict(enabled=True))
        try:
            raw = self._read_response().notification.custom.custom_notification
            frame = self.hall_pb2.Snapshot.FromString(raw.payload)
            self.assertEqual((frame.first_key, frame.phase, frame.target), (41, 3, 41))
            self.assertEqual(frame.token, 0xFEDCBA98)
            self.assertEqual(frame.noise, bytes([44, 1]))
            self.assertEqual(frame.status, bytes([1]))
            self.assertEqual(frame.sensors[10:12], bytes([62, 187]))
            self.assertEqual(int.from_bytes(frame.sensors[:2], "little"), 1480)
        finally:
            self.call(diagnostics={})
            self.call(cancel_calibration=dict(first_key=41))

    def test_wired_stream(self):
        pb = self.hall_pb2
        reply = self.call(stream=dict(enabled=True, floor=25, interval_ms=100))
        self.assertTrue(reply.enabled)
        self.assertEqual(reply.floor, 25)
        self.assertEqual(reply.interval_ms, 100)
        try:
            notification = self._read_response().notification.custom.custom_notification
            frame = pb.Snapshot.FromString(notification.payload)
            self.assertEqual(frame.first_key, 41)
            self.assertEqual(frame.levels, bytes([255, 25, 99]))
            self.assertEqual(frame.contacts, bytes([36]))
        finally:
            self.assertFalse(self.call(stream={}).enabled)


if __name__ == "__main__":
    unittest.main()
