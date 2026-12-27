#!/usr/bin/env python3
"""Keep PR package builds on canonical recipes with isolated, profile-exact caches."""

from contextlib import redirect_stdout
import io
from pathlib import Path
import os
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_appimage
import build_qt_backport
from build_ci_packages import command_for
from check_package_report import check_report
import package_arch
import package_rpm
from qualification_evidence import digest
from reproducible_build import (DEPENDENCY_EPOCH, compile_command, dependency_environment,
                                set_tree_times, source_date_epoch)


@unittest.skipUnless(shutil.which("mksquashfs") and shutil.which("unsquashfs"),
                     "requires squashfs-tools")
class AppImageArchiveGateTests(unittest.TestCase):
    def test_workflow_gate_reads_stored_modes_under_restrictive_umask(self):
        workflow = (ROOT / ".github/workflows/build-native.yml").read_text()
        block = workflow.split("      - name: Check archived AppImage launcher permissions\n", 1)[1]
        block = block.split("      - name: Test archive permission gate", 1)[0].split("        run: |\n", 1)[1]
        script = "\n".join(line[10:] for line in block.splitlines()) + "\n"
        with tempfile.TemporaryDirectory(prefix="licasa-archive-gate-") as temporary:
            work = Path(temporary)
            payload = work / "input"
            (payload / "usr/bin").mkdir(parents=True)
            for name in ("AppRun", "AppRun.lifecycle-original", "usr/bin/licasa"):
                path = payload / name
                path.write_text("fixture\n")
                path.chmod(0o755)
            (payload / "AppRun.wrapped").symlink_to("usr/bin/licasa")
            for path in (payload, payload / "usr", payload / "usr/bin"):
                path.chmod(0o755)
            output = work / "build/candidate-native/ubuntu-24.04"
            output.mkdir(parents=True)
            image = output / "Licasa-1.0.0-x86_64.AppImage"
            archive = work / "fixture.squashfs"
            for bad in (None, "root", "AppRun", "usr/bin/licasa"):
                with self.subTest(bad=bad):
                    target = payload if bad == "root" else payload / bad if bad else None
                    if target:
                        target.chmod(0o700)
                    subprocess.run(["mksquashfs", str(payload), str(archive), "-noappend",
                                    "-processors", "1", "-no-progress"], check=True,
                                   capture_output=True, timeout=30)
                    # Exit before the archive bytes: dash would run them as commands.
                    header = b"#!/bin/sh\nprintf '4096\\n'\nexit\n"
                    image.write_bytes(header + b" " * (4096 - len(header)) + archive.read_bytes())
                    image.chmod(0o755)
                    result = subprocess.run(["bash", "-c", "umask 077\n" + script], cwd=work,
                                            env=dict(os.environ, VERSION="1.0.0"),
                                            capture_output=True, text=True, timeout=30)
                    self.assertEqual(result.returncode == 0, bad is None, result.stderr)
                    if bad:
                        self.assertIn("lacks public read/execute", result.stderr)
                        target.chmod(0o755)
                    archive.unlink()


class CiPackageBuildTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="licasa PR package ")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def command(self, target, reuse=False):
        return command_for(target, image="candidate-builder", output=self.root / "packages",
            dependencies=self.root / target, jobs=3, reuse=reuse, source=self.root / "source")

    def test_ubuntu_uses_canonical_recipe_and_private_runtime_locations(self):
        command = self.command("ubuntu-24.04", reuse=True)
        self.assertEqual(command[-3:], ["candidate-builder", "bash", "/source/packaging/verify-fresh-build.sh"])
        self.assertIn("LICASA_REUSE_DEPENDENCIES=true", command)
        self.assertTrue(any(value.endswith(":/source:ro") for value in command))
        self.assertTrue(any(value.endswith(":/work/licasa/build/deps/qt-ffmpeg-runtime-release") for value in command))
        self.assertNotIn("--privileged", command)

    def test_debian_profile_cache_requires_its_receipt_and_never_reuses_ubuntu_paths(self):
        with self.assertRaisesRegex(ValueError, "provenance"):
            self.command("debian-13", reuse=True)
        command = self.command("debian-13")
        script = command[command.index("-ec") + 1]
        self.assertIn("tools/build_debian_deb.py", script)
        self.assertIn("--exclude='./build*'", script)
        self.assertNotIn("cp -a", script)
        self.assertTrue(any("debian-6.8.2/qt-ffmpeg-runtime-release" in value for value in command))
        self.assertIn("--skip-dependencies", self.command("debian-13", reuse=True))

    def test_pr_report_cannot_qualify_a_different_artifact(self):
        package = self.root / "candidate.deb"
        package.write_bytes(b"candidate")
        report = {"package_sha256": "a" * 64}
        with self.assertRaisesRegex(ValueError, "different candidate"):
            check_report(report, {}, {}, package)
        report["package_sha256"] = digest(package)
        with patch("check_package_report.validate_report") as strict:
            check_report(report, {"id": "candidate"}, {}, package)
            strict.assert_called_once_with(report, {"id": "candidate"}, {})

    def test_desktop_test_runner_uses_real_user_credentials_and_preserves_arguments(self):
        probe = '''import os, pathlib, sys
assert os.getuid() == os.geteuid() != 0
assert 0 not in os.getgroups()
assert sys.argv[1] == "argument with spaces"
if sys.argv[2] == "root-parent":
    home = pathlib.Path(os.environ["HOME"])
    assert home == pathlib.Path.cwd()
    assert home.stat().st_uid == os.geteuid()
    assert home.stat().st_mode & 0o777 == 0o700
    assert os.getgroups() == []
    assert pathlib.Path(os.environ["XDG_RUNTIME_DIR"]).stat().st_uid == os.geteuid()
print("credentials verified")
'''
        completed = subprocess.run([sys.executable, str(ROOT / "tests/run_unprivileged.py"),
                                    "-c", probe, "argument with spaces",
                                    "root-parent" if os.geteuid() == 0 else "user-parent"],
                                   capture_output=True, text=True, timeout=10)
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn("credentials verified", completed.stdout)

    def test_desktop_test_runner_propagates_failure(self):
        completed = subprocess.run([sys.executable, str(ROOT / "tests/run_unprivileged.py"),
                                    "-c", "raise SystemExit(23)"], timeout=10)
        self.assertEqual(completed.returncode, 23)

    def test_native_desktop_runner_enforces_permissions_and_preserves_environment(self):
        probe = '''import os, pathlib, sys, tempfile
assert os.getuid() == os.geteuid() != 0
assert 0 not in os.getgroups()
assert sys.argv[1:4] == ["argument with spaces", "-platform", "offscreen"]
assert os.environ["QT_QPA_PLATFORM"] == "offscreen"
assert os.environ["LD_LIBRARY_PATH"] == "/test/private runtime/lib"
if sys.argv[4] == "root-parent":
    assert "DBUS_SESSION_BUS_ADDRESS" not in os.environ
with tempfile.TemporaryDirectory() as temporary:
    directory = pathlib.Path(temporary)
    directory.chmod(0o500)
    try:
        try:
            (directory / "must-not-exist").write_text("root would bypass this")
        except PermissionError:
            pass
        else:
            raise AssertionError("permission-denial injection was ineffective")
    finally:
        directory.chmod(0o700)
print("native credentials and denial verified")
'''
        environment = dict(os.environ, QT_QPA_PLATFORM="offscreen",
                           LD_LIBRARY_PATH="/test/private runtime/lib",
                           DBUS_SESSION_BUS_ADDRESS="deliberate-test-session")
        completed = subprocess.run(
            [sys.executable, str(ROOT / "tests/run_unprivileged.py"), "--exec",
             "/bin/sh", "-c", 'exec "$@"', "native test", sys.executable, "-c", probe,
             "argument with spaces", "-platform", "offscreen",
             "root-parent" if os.geteuid() == 0 else "user-parent"],
            env=environment, capture_output=True, text=True, timeout=10)
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn("native credentials and denial verified", completed.stdout)

    def test_native_desktop_runner_preserves_failures_and_signals(self):
        for script, expected in [("exit 23", 23),
                                 ("kill -TERM $$", 128 + signal.SIGTERM
                                  if os.geteuid() == 0 else -signal.SIGTERM)]:
            with self.subTest(script=script):
                completed = subprocess.run(
                    [sys.executable, str(ROOT / "tests/run_unprivileged.py"),
                     "--exec", "/bin/sh", "-c", script], timeout=10)
                self.assertEqual(completed.returncode, expected)

    def test_native_desktop_runner_rejects_missing_command(self):
        completed = subprocess.run(
            [sys.executable, str(ROOT / "tests/run_unprivileged.py"), "--exec"],
            capture_output=True, text=True, timeout=10)
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("Expected", completed.stderr)


class ReproducibleBuildTests(unittest.TestCase):
    """SOURCE_DATE_EPOCH alone switches byte-identical building on."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="licasa reproducible ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def test_compile_steps_turn_off_address_randomization_only_when_dated(self):
        build = ("cmake", "--build", self.root)
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": ""}):
            self.assertIsNone(source_date_epoch())
            self.assertEqual(compile_command(*build), ["cmake", "--build", str(self.root)])
            self.assertEqual(dependency_environment()["SOURCE_DATE_EPOCH"], "")
            os.environ.pop("QT_HASH_SEED", None)
            self.assertNotIn("QT_HASH_SEED", dependency_environment())
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "1700000000"}):
            self.assertEqual(compile_command(*build),
                             ["setarch", platform.machine(), "-R", "cmake", "--build", str(self.root)])
            # Cached dependencies outlive the commit that built them.
            self.assertEqual(dependency_environment()["SOURCE_DATE_EPOCH"], str(DEPENDENCY_EPOCH))
            # qsb writes shader variants in hash order.
            self.assertEqual(dependency_environment()["QT_HASH_SEED"], "0")
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "yesterday"}), \
                self.assertRaisesRegex(ValueError, "whole seconds"):
            compile_command(*build)

    def test_portable_qt_gets_the_stable_generator_and_a_fixed_hash_seed(self):
        patched, environments = [], []
        arguments = ["build_appimage", "--work-dir", str(self.root / "work"),
                     "--output-dir", str(self.root / "output")]
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "1700000000"}), \
                patch.object(sys, "argv", arguments), \
                patch.object(platform, "freedesktop_os_release",
                             return_value={"ID": "ubuntu", "VERSION_ID": "22.04"}), \
                patch.object(platform, "machine", return_value="x86_64"), \
                patch.object(os, "confstr", return_value="glibc 2.35"), \
                patch.object(build_appimage, "fetch_archive",
                             lambda directory, url, *_, **__: directory / url.rsplit("/", 1)[1]), \
                patch.object(build_appimage, "unpack",
                             lambda archive, directory: directory / archive.name), \
                patch.object(build_appimage, "patch_qt_module",
                             lambda source, name: patched.append((source.name.split("-")[0], name))), \
                patch.object(build_appimage, "run", lambda *_, **__: None), \
                patch.object(build_appimage, "build_qt",
                             lambda *values: environments.append(values[-1])), \
                patch.object(build_appimage, "build_application", lambda *_, **__: None):
            build_appimage.main()
        self.assertIn(("qtdeclarative", "qt-6.4.2-qmlcachegen-declaration-order.patch"), patched)
        self.assertTrue((ROOT / "packaging/patches" / patched[-1][1]).is_file())
        self.assertEqual(environments[0]["QT_HASH_SEED"], "0")

    def test_module_build_loads_the_libraries_it_has_just_built(self):
        work, prefix = self.root.resolve() / "qt", self.root.resolve() / "qt-sdk"
        build = work / "qt-backport-build"
        for directory in (work / "qtdeclarative-everywhere-src-6.4.2/LICENSES",
                          build / "lib", prefix / "lib"):
            directory.mkdir(parents=True)
        (build / "CMakeCache.txt").write_text("")
        (build / "lib/libQt6Quick.so.6.4.2").write_bytes(b"quick")
        searched = []

        def run(command, *, env=None, **_):
            if env is not None:
                searched.append(env["LD_LIBRARY_PATH"].split(os.pathsep))
            return subprocess.CompletedProcess(command, 0)

        arguments = ["build_qt_backport", "--work-dir", str(work), "--qt-prefix", str(prefix)]
        with patch.object(sys, "argv", arguments), \
                patch.object(build_qt_backport, "fetch_archive", lambda *_, **__: None), \
                patch.object(build_qt_backport, "configured_qt_version", lambda _: "6.4.2"), \
                patch.object(build_qt_backport.subprocess, "run", run), \
                redirect_stdout(io.StringIO()):
            build_qt_backport.main()
        # An older QML compiler in a reused prefix must not stand in for the new one.
        self.assertEqual([entries[:2] for entries in searched],
                         [[str(build / "lib"), str(prefix / "lib")]] * 2)

    def test_dated_package_containers_receive_the_date_and_may_run_setarch(self):
        for target in ("ubuntu-24.04", "debian-13"):
            with self.subTest(target=target):
                options = dict(image="candidate-builder", output=self.root / "packages",
                               dependencies=self.root / target, jobs=3, reuse=False, source=self.root)
                plain = command_for(target, **options)
                self.assertFalse([word for word in plain
                                  if "SOURCE_DATE_EPOCH" in word or "seccomp" in word])
                dated = command_for(target, **options, epoch=1700000000)
                image = dated.index("candidate-builder")
                self.assertLess(dated.index("SOURCE_DATE_EPOCH=1700000000"), image)
                self.assertLess(dated.index("seccomp=unconfined"), image)

    def test_wrapper_packages_are_dated_inside_their_containers(self):
        appimage = self.root / "Licasa-1.2.3-x86_64.AppImage"
        appimage.write_bytes(b"portable")
        wrappers = ((package_rpm, "licasa-appimage-1.2.3-1.fc44.x86_64.rpm", "_buildhost"),
                    (package_arch, "licasa-appimage-1.2.3-1-x86_64.pkg.tar.zst", "makepkg"))
        for module, package, evidence in wrappers:
            for epoch in ("", "1700000000"):
                with self.subTest(module=module.__name__, epoch=epoch):
                    output = self.root / f"{module.__name__}-{epoch}"
                    containers = []

                    def run(command, **_):
                        if command[:2] == ["docker", "run"]:
                            containers.append(" ".join(command))
                            (output / package).write_bytes(b"package")

                    with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": epoch}), \
                            patch.object(module.subprocess, "run", run), \
                            patch.object(sys, "argv", [module.__name__, str(appimage),
                                                       "--output-dir", str(output)]), \
                            redirect_stdout(io.StringIO()):
                        module.main()
                    self.assertEqual(len(containers), 1)
                    self.assertEqual("SOURCE_DATE_EPOCH=1700000000" in containers[0], bool(epoch))
                    if epoch:
                        self.assertIn(evidence, containers[0])

    def test_staged_packages_get_one_time_without_following_links(self):
        outside = self.root / "outside"
        outside.write_text("not packaged\n")
        os.utime(outside, (1000, 1000))
        stage = self.root / "stage"
        (stage / "usr/bin").mkdir(parents=True)
        (stage / "usr/bin/licasa").write_text("binary\n")
        os.utime(stage / "usr/bin/licasa", (2000, 2000))
        (stage / "usr/outside").symlink_to(outside)
        (stage / "usr/dangling").symlink_to("missing")
        set_tree_times(stage, 1700000000)
        for path in (stage, *stage.rglob("*")):
            self.assertEqual(path.lstat().st_mtime, 1700000000, path)
        self.assertEqual(outside.stat().st_mtime, 1000)

    def test_every_release_package_step_is_dated_by_its_commit(self):
        workflows = ROOT / ".github/workflows"
        for name, build in (("build-native.yml", "python3 tools/build_ci_packages.py"),
                            ("build-native.yml", "licasa-verification:appimage python3"),
                            ("ci.yml", "python3 tools/package_rpm.py")):
            with self.subTest(build=build):
                step = (workflows / name).read_text().split(build, 1)[0].rsplit("      - ", 1)[1]
                self.assertIn("SOURCE_DATE_EPOCH=$(git log -1 --format=%ct)\n", step)
                self.assertIn("export SOURCE_DATE_EPOCH\n", step)
                if "appimage" in build:
                    self.assertIn("-e SOURCE_DATE_EPOCH --security-opt seccomp=unconfined", step)


if __name__ == "__main__":
    unittest.main()
