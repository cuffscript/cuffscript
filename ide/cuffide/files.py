"""Names, links, copies and safe writes of files. Nothing here needs a window."""

import codecs
import errno
import os
import shutil
import stat
import sys
from pathlib import Path


WINDOWS_RESERVED_NAMES = {"CON", "PRN", "AUX", "NUL"} | {
    f"{prefix}{number}" for prefix in ("COM", "LPT") for number in range(1, 10)
}


def resolve_path(path):
    try:
        return Path(path).resolve()
    except OSError:
        return Path(path)


def is_link(path):
    """True for a symlink, and for a junction, the other kind of link to a folder on Windows."""
    try:
        info = os.lstat(path)
    except OSError:
        return False
    junction = getattr(stat, "IO_REPARSE_TAG_MOUNT_POINT", None)
    return stat.S_ISLNK(info.st_mode) or (
        junction is not None and info.st_reparse_tag == junction
    )


def is_directory(path):
    try:
        return path.is_dir()
    except OSError:
        return False


def check_name(name):
    name = name.strip()
    if not name or name in (".", ".."):
        raise ValueError("Enter a name.")
    if "/" in name or "\\" in name or "\0" in name:
        raise ValueError("A name cannot contain / or \\.")
    if len(name.encode("utf-8")) > 255:
        raise ValueError("That name is too long.")
    if os.name == "nt":
        if any(char in '<>:"|?*' or ord(char) < 32 for char in name):
            raise ValueError('A name cannot contain any of < > : " | ? *')
        if name[-1] in ". ":
            raise ValueError("A name cannot end with a dot or a space.")
        if name.split(".")[0].rstrip().upper() in WINDOWS_RESERVED_NAMES:
            raise ValueError("That name is reserved by Windows.")
    return name


def resolve_folder(path):
    """The path with its folder resolved but the last name kept (a symlink stays itself)."""
    return Path(os.path.realpath(path.parent)) / path.name


def parts_below(path, base):
    """The parts of path below base, or None when path is not base or inside it."""
    path_parts, base_parts = Path(path).parts, Path(base).parts
    if len(path_parts) < len(base_parts) or any(
        os.path.normcase(a) != os.path.normcase(b)
        for a, b in zip(path_parts, base_parts)
    ):
        return None
    return path_parts[len(base_parts) :]


def moved_path(current, old_base, new_base):
    rest = parts_below(current, old_base)
    return None if rest is None else Path(new_base, *rest)


def unique_copy_path(path):
    stem, suffix = (
        (path.name, "") if is_directory(path) else (path.stem, path.suffix)
    )
    number = 1
    while True:
        label = " copy" if number == 1 else f" copy {number}"
        candidate = path.with_name(f"{stem}{label}{suffix}")
        if not os.path.lexists(candidate):
            return candidate
        number += 1


def force_remove(function, path, error):
    # A read-only file blocks deletion on Windows: clear the flag and try once more. Any other failure is reported.
    if os.name != "nt" or function not in (os.unlink, os.remove, os.rmdir):
        raise error if isinstance(error, BaseException) else error[1]
    os.chmod(path, 0o700)
    function(path)


def delete_path(path):
    if is_link(path) or not is_directory(path):
        try:
            os.unlink(path)
        except (IsADirectoryError, PermissionError):
            if not is_directory(path):
                raise
            os.rmdir(path)  # a directory link on Windows
        return
    keyword = "onexc" if sys.version_info >= (3, 12) else "onerror"
    shutil.rmtree(path, **{keyword: force_remove})


def disk_stamp(path):
    try:
        info = os.stat(path)
        return (info.st_mtime_ns, info.st_size)
    except OSError:
        return None


def create_temp(directory, prefix, suffix="", mode=0o600):
    """Create a new file in directory and return (descriptor, path). tempfile.mkstemp is not used: on Windows it
    takes a denied create for a name clash and retries thousands of times in a folder the user cannot write
    to, such as Program Files, which freezes the IDE."""
    flags = os.O_RDWR | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOINHERIT", 0)
    for _ in range(100):
        name = os.path.join(str(directory), f"{prefix}{os.urandom(6).hex()}{suffix}")
        try:
            return os.open(name, flags, mode), name
        except FileExistsError:
            continue
    raise FileExistsError(f"Could not find a free temporary file name in {directory}")


def write_file(path, text, line_ending, bom):
    """Write via a temporary file and rename, so a crash or full disk cannot leave a
    half-written script. Symlinks are followed and file permissions are kept."""
    data = text.replace("\n", line_ending).encode("utf-8")
    if bom:
        data = codecs.BOM_UTF8 + data
    target = os.path.realpath(path)
    try:
        descriptor, temp_name = create_temp(
            os.path.dirname(target),
            ".cuffscript_save_",
            mode=0o600 if os.path.exists(target) else 0o666,
        )
    except OSError as exc:
        if exc.errno in (errno.ENOSPC, errno.EDQUOT):
            raise
        temp_name = None  # a folder that cannot be written to: the file itself still may be
    if temp_name is not None:
        try:
            # A failure here leaves the script as it was: writing into it instead would empty it first.
            with os.fdopen(descriptor, "wb") as file:
                file.write(data)
                file.flush()
                try:
                    os.fsync(file.fileno())
                except OSError as exc:
                    if exc.errno not in (errno.EINVAL, errno.ENOTSUP):
                        raise
            try:
                shutil.copymode(target, temp_name)
            except OSError:
                pass
            try:
                os.replace(temp_name, target)
                return
            except OSError:
                pass  # the script is locked against being replaced
        finally:
            try:
                os.unlink(temp_name)
            except OSError:
                pass
    with open(target, "wb") as file:
        file.write(data)
