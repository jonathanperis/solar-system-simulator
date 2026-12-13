"""Exercise the public CLI and parse its physical, streaming CSV output."""
import csv
import errno
import io
import math
import os
import resource
import signal
import stat
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNNER = ROOT / os.environ.get("SOLAR_LAB_BINARY", "build/solar-lab")


class HeadlessLab(unittest.TestCase):
    def run_lab(self, *args, timeout=60):
        return subprocess.run([str(RUNNER), *args], capture_output=True, text=True, timeout=timeout)

    def test_replayable_samples_and_integrator_comparison(self):
        args = ["--scene", "circular", "--duration", "86400", "--dt", "300", "--sample", "43200"]
        a = self.run_lab(*args)
        b = self.run_lab(*args)
        self.assertEqual(a.returncode, 0, a.stderr)
        self.assertEqual(a.stdout, b.stdout)
        self.assertIn("# scene: circular", a.stdout)
        self.assertIn("# dt_seconds: 300", a.stdout)
        self.assertIn("# revision:", a.stdout)
        rows = list(csv.DictReader(io.StringIO("\n".join(line for line in a.stdout.splitlines() if not line.startswith("#")))))
        self.assertEqual(len(rows), 6)
        earth = rows[-1]
        self.assertEqual(float(earth["time_s"]), 86400)
        self.assertEqual(int(earth["tick"]), 288)
        self.assertEqual(earth["name"], "Earth")
        radius = math.hypot(float(earth["x_m"]), float(earth["z_m"]))
        self.assertLess(abs(radius / 149597870700 - 1), 1e-6)
        self.assertIn("# contact_monitor: on", a.stdout)
        self.assertEqual(earth["contact_sphere_crossed"], "0")
        euler = self.run_lab(*args, "--integrator", "euler")
        self.assertEqual(euler.returncode, 0, euler.stderr)
        self.assertNotEqual(euler.stdout, a.stdout)
        yoshida = self.run_lab(*args, "--integrator", "yoshida4")
        self.assertEqual(yoshida.returncode, 0, yoshida.stderr)
        self.assertIn("# integrator: yoshida4", yoshida.stdout)
        self.assertNotEqual(yoshida.stdout, a.stdout)

    def test_new_lessons_list_and_run_in_cli(self):
        listed = self.run_lab("--lessons")
        self.assertEqual(listed.returncode, 0, listed.stderr)
        names = listed.stdout.splitlines()
        self.assertEqual(names[-4:], ["j2-precession", "lagrange", "transfer", "gr-precession"])
        for scene in names[-4:]:
            with self.subTest(scene=scene):
                result = self.run_lab("--scene", scene, "--integrator", "yoshida4", "--duration", "300", "--dt", "15", "--sample", "300")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f"# scene: {scene}", result.stdout)
                self.assertIn("# integrator: yoshida4", result.stdout)
        bad_core = self.run_lab("--scene", "core", "--integrator", "yoshida4")
        self.assertNotEqual(bad_core.returncode, 0)
        self.assertEqual(bad_core.stdout, "")
        self.assertTrue(bad_core.stderr)

    def test_invalid_or_unaligned_inputs_fail_without_csv(self):
        for args in [("--dt", "nan"), ("--duration", "31"), ("--sample", "14"),
                     ("--scene", "typo"), ("--velocity-factor", "0"), ("--dt", "0"),
                     ("--integrator", "rk4"), ("--scene", "core", "--integrator", "euler"),
                     ("--scene", "phobos", "--velocity-factor", "0.5")]:
            with self.subTest(args=args):
                result = self.run_lab(*args)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(result.stdout, "")
                self.assertTrue(result.stderr)

    def test_catalog_csv_escapes_names_and_keeps_unknown_values_explicit(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            path = Path(directory) / "experiment.txt"
            path.write_text('SOLAR_EXPERIMENT_V1 2461200.5\n1000000\tA, "quoted"\t1\t0\t0\t0\t0\t2461200.5\t0\t0\t2\t2\n')
            result = self.run_lab("--experiment", str(path), "--duration", "15", "--sample", "15")
            self.assertEqual(result.returncode, 0, result.stderr)
            rows = list(csv.DictReader(io.StringIO("\n".join(line for line in result.stdout.splitlines() if not line.startswith("#")))))
            self.assertEqual(rows[-1]["name"], 'A, "quoted"')
            self.assertEqual(rows[-1]["mass_kg"], "")
            self.assertEqual(rows[-1]["mass_quality"], "unknown")
            self.assertEqual(rows[-1]["radius_m"], "")
            self.assertEqual(rows[-1]["radius_quality"], "unknown")

    def test_help_version_collision_flags_catalog_and_bad_cli_combinations(self):
        help_res = self.run_lab("--help")
        self.assertEqual(help_res.returncode, 0, help_res.stderr)
        self.assertIn("solar-lab", help_res.stdout)
        ver_res = self.run_lab("--version")
        self.assertEqual(ver_res.returncode, 0, ver_res.stderr)
        self.assertTrue(ver_res.stdout.strip())

        for policy in ("bounce", "merge"):
            with self.subTest(collision=policy):
                res = self.run_lab("--scene", "collision", "--collision", policy, "--dt", "0.1",
                                   "--duration", "1", "--sample", "1")
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertIn(f"# collision_policy: {policy}", res.stdout)

        # Default --catalog (no arg) and giant-planet systems list properly.
        for args in (("--catalog",), ("--catalog", "jupiter-system"), ("--catalog", "saturn-system")):
            with self.subTest(args=args):
                res = self.run_lab(*args)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertTrue(res.stdout.startswith("id\tname\tkind\tparent\n"))

        # Hex float and leading whitespace rejected by CLI number parser.
        for bad in (("--dt", "0x1p4"), ("--dt", " 15"), ("--duration", "0x10p0")):
            with self.subTest(bad=bad):
                res = self.run_lab(*bad)
                self.assertEqual(res.returncode, 2)
                self.assertEqual(res.stdout, "")

        # --experiment rejects disallowed physics overrides.
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            exp = Path(directory) / "exp.txt"
            exp.write_text('SOLAR_EXPERIMENT_V1 2461200.5\n1000000\tObj\t1\t0\t0\t0\t0\t2461200.5\t0\t0\t2\t2\n')
            for extra in (("--dt", "30"), ("--scene", "core"), ("--integrator", "euler")):
                with self.subTest(extra=extra):
                    res = self.run_lab("--experiment", str(exp), *extra)
                    self.assertEqual(res.returncode, 2)
                    self.assertEqual(res.stdout, "")

            # --output --events writes to a file named "--events", not an events scan.
            res = subprocess.run([str(RUNNER), "--duration", "15", "--sample", "15", "--output", "--events"],
                                 cwd=directory, capture_output=True, text=True, timeout=60)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertTrue((Path(directory) / "--events").read_text().startswith("# solar-lab-v1"))

    def test_comparison_descriptor_replays_both_series(self):
        result = self.run_lab("--compare", str(ROOT / "examples/collision.solar"))
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = list(csv.DictReader(io.StringIO("\n".join(line for line in result.stdout.splitlines() if not line.startswith("#")))))
        self.assertEqual(len(rows), 21)
        self.assertEqual(rows[-1]["body_count_a"], "2")
        self.assertEqual(rows[-1]["body_count_b"], "1")
        self.assertEqual(rows[-1]["position_difference_m"], "")
        self.assertEqual(rows[-1]["subject_present_b"], "0")

    @unittest.skipUnless(os.name == "posix", "POSIX file permission contract")
    def test_csv_permissions_preserve_new_and_existing_file_contracts(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            for index, (mask, existing, expected) in enumerate(((0, None, 0o600), (0o777, None, 0o600), (0, 0o640, 0o640))):
                with self.subTest(umask=mask, existing=existing):
                    output = Path(directory) / f"series-{index}.csv"
                    if existing is not None:
                        output.write_text("old output")
                        output.chmod(existing)
                    result = subprocess.run([str(RUNNER), "--duration", "15", "--sample", "15", "--output", str(output)],
                                            capture_output=True, text=True, umask=mask)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(stat.S_IMODE(output.stat().st_mode), expected)
                    self.assertTrue(output.read_text().startswith("# solar-lab-v1"))

    def test_catalog_lists_all_scenes_and_reports_them_on_error(self):
        for scene in ("pluto-system", "didymos-system", "patroclus-system"):
            with self.subTest(scene=scene):
                result = self.run_lab("--catalog", scene)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertTrue(result.stdout.startswith("id\tname\tkind\tparent\n"))
        bad = self.run_lab("--catalog", "unknown-scene")
        self.assertEqual(bad.returncode, 2)
        self.assertEqual(bad.stdout, "")
        for scene in ("core", "jupiter-system", "saturn-system", "uranus-system",
                      "neptune-system", "pluto-system", "didymos-system", "patroclus-system"):
            self.assertIn(scene, bad.stderr)

    def test_compare_rejects_hex_floats_and_malformed_whitespace(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            for name, content in (
                ("hex.solar", "SOLAR_LAB_V1 circular 0x1p0 verlet 300 none verlet 150 none 3600 86400\n"),
                ("crlf.solar", "SOLAR_LAB_V1 circular 1 verlet 300 none verlet 150 none 3600 86400\r\n"),
                ("multiline.solar", "SOLAR_LAB_V1 circular\n1 verlet 300 none verlet 150 none 3600 86400\n"),
            ):
                with self.subTest(descriptor=name):
                    path = Path(directory) / name
                    path.write_text(content)
                    result = self.run_lab("--compare", str(path))
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertTrue(result.stderr)

    def test_work_beyond_the_tick_cap_is_refused_before_running(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            descriptor = Path(directory) / "huge.solar"
            descriptor.write_text("SOLAR_LAB_V1 circular 1 verlet 3600 none verlet 3600 none 3600 3.6e18\n")
            for args in [("--dt", "0.01", "--duration", "9e13", "--sample", "100"),
                         ("--dt", "1", "--duration", "1000000001", "--sample", "1000000001"),
                         ("--compare", str(descriptor))]:
                with self.subTest(args=args):
                    result = subprocess.run([str(RUNNER), *args], capture_output=True, text=True, timeout=30)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(result.stdout, "")
                    self.assertTrue(result.stderr)

    def test_inputs_with_embedded_nul_are_rejected(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            descriptor = Path(directory) / "nul.solar"
            descriptor.write_bytes((ROOT / "examples/collision.solar").read_bytes() + b"\0junk")
            result = self.run_lab("--compare", str(descriptor))
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, "")

    @unittest.skipUnless(os.name == "posix", "POSIX symlink semantics")
    def test_csv_output_refuses_symlinks_without_touching_the_target(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            target = Path(directory) / "precious.txt"
            target.write_text("keep me")
            for name, link_to in (("link.csv", target), ("dangling.csv", Path(directory) / "missing.txt")):
                with self.subTest(link=name):
                    link = Path(directory) / name
                    link.symlink_to(link_to)
                    result = self.run_lab("--duration", "15", "--sample", "15", "--output", str(link))
                    self.assertNotEqual(result.returncode, 0)
                    self.assertTrue(link.is_symlink())
                    self.assertEqual(target.read_text(), "keep me")
                    self.assertFalse((Path(directory) / "missing.txt").exists())
            self.assertEqual(sorted(p.name for p in Path(directory).iterdir()), ["dangling.csv", "link.csv", "precious.txt"])

    @unittest.skipUnless(hasattr(os, "mkfifo"), "POSIX FIFO semantics")
    def test_csv_output_refuses_fifos_without_blocking(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            fifo = Path(directory) / "pipe.csv"
            os.mkfifo(fifo)
            result = subprocess.run([str(RUNNER), "--duration", "15", "--sample", "15", "--output", str(fifo)],
                                    capture_output=True, text=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertTrue(stat.S_ISFIFO(fifo.stat().st_mode))
            self.assertEqual([p.name for p in Path(directory).iterdir()], ["pipe.csv"])

    @unittest.skipUnless(os.name == "posix", "POSIX file-size limit")
    def test_failed_run_leaves_no_partial_csv(self):
        def limit_file_size():
            # Writes past 4 KiB fail with EFBIG instead of killing the process,
            # simulating a full disk midway through a long series.
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (4096, 4096))

        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            existing = Path(directory) / "existing.csv"
            existing.write_text("previous complete output")
            existing.chmod(0o640)
            fresh = Path(directory) / "fresh.csv"
            for output in (existing, fresh):
                with self.subTest(output=output.name):
                    result = subprocess.run([str(RUNNER), "--duration", "864000", "--sample", "15", "--output", str(output)],
                                            capture_output=True, text=True, preexec_fn=limit_file_size, timeout=60)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("CSV", result.stderr)
            self.assertEqual(existing.read_text(), "previous complete output")
            self.assertEqual(stat.S_IMODE(existing.stat().st_mode), 0o640)
            self.assertFalse(fresh.exists())
            self.assertEqual([p.name for p in Path(directory).iterdir()], ["existing.csv"])

    @unittest.skipUnless(os.name == "posix", "POSIX file permission contract")
    def test_successful_run_replaces_existing_output_completely(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            output = Path(directory) / "series.csv"
            output.write_text("x" * 100000)
            result = self.run_lab("--duration", "15", "--sample", "15", "--output", str(output))
            self.assertEqual(result.returncode, 0, result.stderr)
            text = output.read_text()
            self.assertTrue(text.startswith("# solar-lab-v1"))
            self.assertNotIn("x" * 10, text)
            self.assertEqual([p.name for p in Path(directory).iterdir()], ["series.csv"])

    @unittest.skipUnless(os.name == "posix" and os.geteuid() != 0, "POSIX permissions for a non-root user")
    def test_read_only_destination_is_refused_before_running(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            output = Path(directory) / "locked.csv"
            output.write_text("keep me")
            output.chmod(0o444)
            result = self.run_lab("--duration", "15", "--sample", "15", "--output", str(output))
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(os.strerror(errno.EACCES), result.stderr)
            self.assertEqual(output.read_text(), "keep me")
            self.assertEqual(stat.S_IMODE(output.stat().st_mode), 0o444)
            self.assertEqual([p.name for p in Path(directory).iterdir()], ["locked.csv"])

    def test_empty_or_directory_output_paths_are_usage_errors(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            for value in ("", directory + "/", directory + "/missing/"):
                with self.subTest(output=value):
                    result = self.run_lab("--duration", "15", "--sample", "15", "--output", value)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("--output", result.stderr)
            # Existing bare directory (no trailing slash) and missing parent directory fail cleanly.
            for value in (directory, str(Path(directory) / "no-such-parent" / "out.csv")):
                with self.subTest(output=value):
                    result = self.run_lab("--duration", "15", "--sample", "15", "--output", value)
                    self.assertEqual(result.returncode, 1)
                    self.assertEqual(result.stdout, "")
                    self.assertTrue(result.stderr)
            if os.name == "posix" and Path("/dev/null").exists():
                devnull = self.run_lab("--duration", "15", "--sample", "15", "--output", "/dev/null")
                self.assertEqual(devnull.returncode, 1)
                self.assertTrue(devnull.stderr)
            self.assertEqual(list(Path(directory).iterdir()), [])

    @unittest.skipUnless(os.name == "posix", "POSIX signals")
    def test_interrupt_removes_the_temporary_output(self):
        for signum in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            with self.subTest(signal=signum), tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
                output = Path(directory) / "long.csv"
                output.write_text("previous complete output")
                # A ten-year core run takes minutes, leaving time to interrupt it.
                # Reset the tested signal to SIG_DFL in the child so background/nohup
                # runners that inherit SIG_IGN for SIGHUP/SIGINT still exercise cleanup.
                process = subprocess.Popen([str(RUNNER), "--scene", "core", "--days", "3650", "--sample", "86400",
                                            "--output", str(output)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                           preexec_fn=lambda s=signum: signal.signal(s, signal.SIG_DFL))
                try:
                    deadline = time.monotonic() + 30
                    ready = False
                    while time.monotonic() < deadline:
                        entries = [p for p in Path(directory).iterdir() if p.name != "long.csv"]
                        if entries and entries[0].stat().st_size > 0:
                            ready = True
                            break
                        time.sleep(0.05)
                    self.assertTrue(ready, "temporary output never appeared with written data")
                    process.send_signal(signum)
                    process.wait(timeout=30)
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()
                    process.stdout.close()
                    process.stderr.close()
                self.assertEqual(process.returncode, -signum)
                self.assertEqual([p.name for p in Path(directory).iterdir()], ["long.csv"])
                self.assertEqual(output.read_text(), "previous complete output")

    def test_events_scan_emits_verified_rows_and_validates_days(self):
        result = self.run_lab("--events", "--days", "45")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("# epoch: 2026-06-09T00:00 TDB", result.stdout)
        self.assertIn("SPEC A93", result.stdout)
        lines = [line for line in result.stdout.splitlines() if line and not line.startswith("#")]
        self.assertGreaterEqual(len(lines), 3)
        self.assertEqual(lines[0], "at\ttype\tbody\tfov_deg\tsummary")
        rows = list(csv.DictReader(io.StringIO("\n".join(lines)), delimiter="\t"))
        self.assertGreaterEqual(len(rows), 2)
        types = {row["type"] for row in rows}
        self.assertIn("lunar-quarter", types)
        for row in rows:
            self.assertRegex(row["at"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}$")
            self.assertTrue(row["body"])
            fov = float(row["fov_deg"])
            self.assertGreaterEqual(fov, 0.02)
            self.assertLessEqual(fov, 70.0)
            self.assertTrue(row["summary"])

        default_events = self.run_lab("--events")
        self.assertEqual(default_events.returncode, 0, default_events.stderr)
        self.assertIn("# days: 365", default_events.stdout)

        for bad_args in [("--events", "--days", "0"), ("--events", "--days", "-1"),
                         ("--events", "--days", "nan"), ("--events", "--days"),
                         ("--events", "--days", "99999"), ("--events", "--scene", "circular"),
                         ("--events", "--events")]:
            with self.subTest(bad_args=bad_args):
                bad = self.run_lab(*bad_args)
                self.assertNotEqual(bad.returncode, 0)
                self.assertEqual(bad.stdout, "")
                self.assertTrue(bad.stderr)


if __name__ == "__main__":
    unittest.main()
