#!/usr/bin/env python3
"""Byte-identical builds of one commit, switched on by SOURCE_DATE_EPOCH.

CI sets it to the source commit's date. Compilers, rcc, dpkg-deb, mksquashfs,
rpmbuild and makepkg then record that date instead of the clock, and packaging
gives every staged file the same time. Qt 6.4 needs more: qmlcachegen orders
generated declarations by memory address, so the AppImage patches its copy and
compile steps run with address space layout randomization off; qsb writes shader
variants in hash order, so Qt modules build with a fixed hash seed. Without the
variable nothing changes.
"""
from __future__ import annotations

import os
from pathlib import Path
import platform

# CI reuses built dependencies across commits, so they must not carry a
# commit's date: every dependency build records this one instead.
DEPENDENCY_EPOCH = 315532800  # 1980-01-01 00:00 UTC


def source_date_epoch() -> int | None:
    value = os.environ.get("SOURCE_DATE_EPOCH", "")
    if not value:
        return None
    if not value.isdecimal():
        raise ValueError(f"SOURCE_DATE_EPOCH must be whole seconds since 1970, not {value!r}")
    return int(value)


def compile_command(*command: object) -> list[str]:
    """The same command, without address randomization when reproducing bytes."""
    words = [str(word) for word in command]
    if source_date_epoch() is None:
        return words
    return ["setarch", platform.machine(), "-R", *words]


def reproducible_environment(environment: dict[str, str]) -> dict[str, str]:
    """Give Qt a fixed hash seed when reproducing bytes, for builds that run qsb."""
    if source_date_epoch() is not None:
        environment["QT_HASH_SEED"] = "0"
    return environment


def dependency_environment() -> dict[str, str]:
    environment = reproducible_environment(dict(os.environ))
    if source_date_epoch() is not None:
        environment["SOURCE_DATE_EPOCH"] = str(DEPENDENCY_EPOCH)
    return environment


def container_arguments(epoch: int | None, *, compiles: bool) -> list[str]:
    """`docker run` arguments that take the build date into a build container."""
    if epoch is None:
        return []
    arguments = ["-e", f"SOURCE_DATE_EPOCH={epoch}"]
    if compiles:
        # Docker's default seccomp profile refuses the personality() call that
        # setarch -R makes.
        arguments += ["--security-opt", "seccomp=unconfined"]
    return arguments


def set_tree_times(root: Path, epoch: int) -> None:
    """Give a directory and everything below it, links included, one mtime."""
    for directory, folders, files in os.walk(root):
        for name in (*folders, *files):
            os.utime(os.path.join(directory, name), (epoch, epoch), follow_symlinks=False)
    os.utime(root, (epoch, epoch))
