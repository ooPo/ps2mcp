"""The host's side of a target's host: files, kept inside one folder."""

import os
import pathlib
import struct

from . import protocol as p


class HostFiles:
    def __init__(self, root):
        self.root = pathlib.Path(root).resolve()
        self.folder = self.root  # where a program's host: files are, for the run that's on
        self.open_files = {}
        self.next_fd = 1

    def path(self, name, folder=None):
        """A name for a file, as a path under the root (or a folder in it) that can't leave
        the root."""
        name = name.split(":", 1)[-1].replace("\\", "/").lstrip("/")
        path = ((folder or self.root) / name).resolve()
        if path != self.root and self.root not in path.parents:
            raise PermissionError(name)
        return path

    def enter(self, folder):
        """Has the target's host: files looked for in a folder under the root from now on."""
        self.folder = self.path(folder) if folder else self.root
        if not self.folder.is_dir():
            raise FileNotFoundError(folder)
        return self.folder

    def close_all(self):
        for handle in self.open_files.values():
            os.close(handle)
        self.open_files.clear()

    def serve(self, type_, payload):
        """Answers one FILE_ request with the bytes of its reply: a status and a body."""
        try:
            return p.STATUS.pack(p.Status.OK) + self._serve(type_, payload)
        except FileNotFoundError:
            return p.STATUS.pack(p.Status.NOT_FOUND)
        except (OSError, KeyError, struct.error):
            return p.STATUS.pack(p.Status.IO)

    def _serve(self, type_, payload):
        if type_ == p.Type.FILE_OPEN:
            (flags,) = struct.unpack_from("<I", payload)
            name = payload[4:].split(b"\0", 1)[0].decode("utf-8", "replace")
            mode = {1: os.O_RDONLY, 2: os.O_WRONLY, 3: os.O_RDWR}[flags & 3]
            mode |= os.O_APPEND if flags & p.FILE_APPEND else 0
            mode |= os.O_CREAT if flags & p.FILE_CREATE else 0
            mode |= os.O_TRUNC if flags & p.FILE_TRUNCATE else 0
            path = self.path(name, self.folder)
            if path.is_dir():
                raise IsADirectoryError(name)
            fd = self.next_fd
            self.open_files[fd] = os.open(path, mode, 0o644)
            self.next_fd += 1
            return struct.pack("<i", fd)
        if type_ == p.Type.FILE_CLOSE:
            (fd,) = struct.unpack_from("<i", payload)
            os.close(self.open_files.pop(fd))
            return b""
        if type_ == p.Type.FILE_READ:
            fd, size = struct.unpack_from("<iI", payload)
            return os.read(self.open_files[fd], min(size, p.MAX_PAYLOAD - 16))
        if type_ == p.Type.FILE_WRITE:
            (fd,) = struct.unpack_from("<i", payload)
            return struct.pack("<I", os.write(self.open_files[fd], payload[4:]))
        if type_ == p.Type.FILE_SEEK:
            fd, offset, whence = struct.unpack_from("<iiI", payload)
            return struct.pack("<i", os.lseek(self.open_files[fd], offset, whence))
        raise OSError("not a file request")
