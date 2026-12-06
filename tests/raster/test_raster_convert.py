"""Host tests for the actual firmware converter. CUPS 2 supplies independent PWG/URF writers."""
import ctypes as C
import ctypes.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PAGE_BYTES = 470291
NATIVE_WIDTH, NATIVE_HEIGHT = 1616, 2328
HEADER = bytes.fromhex("10fff1031f9001d210ff1000021f8001101f11511d763000ca001809")
TRAILER = bytes.fromhex("1b4a8010fff145")
OK, BAD, UNSUPPORTED, LIMIT, READ_ERROR, WRITE_ERROR = range(6)
INTERRUPTED, PAGE_NOT_FOUND = 7, 8
PBM_HEADER = b"P4\n1616 2328\n"
REVERSED_BITS = bytes(int(f"{byte:08b}"[::-1], 2) for byte in range(256))


def cups_function(lib, name, result, *args):
    func = getattr(lib, name)
    func.restype, func.argtypes = result, args
    return func


def cups_document(path, apple, kind, pages=1, dpi=300, gray=False, gray_chart=False, texture=False):
    libname = ctypes.util.find_library("cups")
    if not libname:
        raise unittest.SkipTest("Requires libcups 2")
    lib = C.CDLL(libname)
    ptr, text, num = C.c_void_p, C.c_char_p, C.c_uint
    media = cups_function(lib, "pwgMediaForPWG", ptr, text)(b"iso_a4_210x297mm")
    init = cups_function(lib, "cupsRasterInitPWGHeader", C.c_int, ptr, ptr, text, C.c_int, C.c_int, text, text)
    open_raster = cups_function(lib, "cupsRasterOpen", ptr, C.c_int, C.c_int)
    write_header = cups_function(lib, "cupsRasterWriteHeader2", num, ptr, ptr)
    write_row = cups_function(lib, "cupsRasterWritePixels", num, ptr, ptr, num)
    close = cups_function(lib, "cupsRasterClose", None, ptr)
    header = C.create_string_buffer(1796)
    assert media and init(header, media, kind.encode("ascii"), dpi, dpi, b"one-sided", None)
    width, height = struct.unpack_from("=II", header, 372)
    struct.pack_into("=I", header, 452, pages)
    bits, ink = int(kind.split("_")[1]), kind.startswith("black")
    white, black = (0, 255) if ink else (255, 0)
    with path.open("wb") as stream:
        raster = open_raster(stream.fileno(), 4 if apple else 3)
        assert raster
        try:
            for page in range(pages):
                assert write_header(raster, header)
                blank = bytes([white]) * ((width * bits + 7) // 8)
                mark = bytearray(blank)
                for x in range(width // 8, width // 4):
                    if bits == 8:
                        mark[x] = 128 if gray else black
                    else:
                        mark[x // 8] ^= 0x80 >> (x % 8)
                mark = bytes(mark)
                if gray_chart:
                    assert bits == 8 and not ink
                    chart = [bytes(level * 16 + 16 * x // width for x in range(width)) for level in range(16)]
                if texture:
                    tiles = [bytes((x * 17 + x // 13 + n * 11) & 255 for x in range(len(blank))) for n in range(32)]
                    if texture == "dense":
                        tiles = [tile[:width//2] + blank[width//2:] for tile in tiles]
                for y in range(height):
                    top = (page + 1) * (height // 5)
                    line = mark if top <= y < top + height // 7 else blank
                    if gray_chart:
                        line = chart[16 * y // height]
                    if texture:
                        band = y if texture == "dense" else y // 80
                        line = tiles[(band + page) % len(tiles)]
                    assert write_row(raster, line, len(line)) == len(line)
        finally:
            close(raster)
    return path.read_bytes(), width, height


def pixel(page, x, y):
    # Native coordinates reverse both the rows and all the bits of each row.
    nx, ny = NATIVE_WIDTH - 1 - x, NATIVE_HEIGHT - 1 - y
    byte = page[len(HEADER) + ny * (NATIVE_WIDTH // 8) + nx // 8]
    return bool(byte & (0x80 >> (nx % 8)))

def tile_dots(page, x0, y0):
    return sum(pixel(page, x, y) for y in range(y0, y0 + 16) for x in range(x0, x0 + 16))


class Raster(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.dir = Path(cls.temp.name)
        cls.program = cls.dir / "convert"
        cls.preview_program = cls.dir / "preview"
        cls.cursor_program = cls.dir / "cursor"
        cls.stream_program = cls.dir / "stream"
        common = [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O2",
                  "-I" + str(ROOT / "firmware/driver"), "-I" + str(ROOT / "firmware/U8Spooler"),
                  ROOT / "firmware/U8Spooler/raster_convert.cpp"]
        subprocess.run(common + [ROOT / "tests/raster/convert.cpp", "-o", cls.program], check=True)
        subprocess.run(common + [ROOT / "tests/raster/cursor.cpp", "-o", cls.cursor_program], check=True)
        subprocess.run(common + [ROOT / "tests/raster/stream.cpp", ROOT / "firmware/U8Spooler/raster_stream.cpp",
                                 "-o", cls.stream_program], check=True)
        subprocess.run(common + [ROOT / "tests/raster/preview.cpp", ROOT / "firmware/U8Spooler/preview.cpp",
                                 "-o", cls.preview_program], check=True)

    def convert(self, data, cap=2 * PAGE_BYTES, length=None, dest=None, stop_at=None, quality=None):
        envelope = self.dir / "job.ipp"
        out = self.dir / "job.prn" if dest is None else dest
        envelope.write_bytes(b"job-info" + data + b"END of queue record")
        args = [self.program, envelope, out, "8", str(len(data) if length is None else length), str(cap)]
        if stop_at is not None or quality is not None:
            args.append(str(stop_at or 0))
        if quality is not None:
            args.append(str(quality))
        res = subprocess.check_output(args, text=True)
        return tuple(map(int, res.split())), out.read_bytes() if dest is None else b""

    def preview(self, data, page, fail_at=0, quality=4):
        source, out = self.dir / "preview.ipp", self.dir / "page.pbm"
        source.write_bytes(b"job-info" + data + b"END of queue record")
        res = subprocess.check_output([self.preview_program, source, out, "8", str(len(data)),
                                       str(page), str(fail_at), str(quality)], text=True)
        return tuple(map(int, res.split())), out.read_bytes()

    def cursor(self, data, quality=4, stop_page=0, stop_at=0, stop_scan=0, max_pages=100):
        source, out = self.dir / "bounded.ipp", self.dir / "captured.prn"
        source.write_bytes(b"job-info" + data + b"END of queue record")
        res = subprocess.check_output([self.cursor_program, source, out, "8", str(len(data)), str(quality),
                                       str(stop_page), str(stop_at), str(stop_scan), str(max_pages)], text=True)
        return tuple(map(int, res.split())), out.read_bytes()

    def compact(self, data, quality=4, step=1436, cap=2**31, mime="", keep_gray=False):
        source, out = self.dir / "network.bin", self.dir / "compact.pwg"
        source.write_bytes(data)
        args = [self.stream_program,source,out,str(quality),str(step),str(cap),mime]
        if keep_gray:
            args.append("preserve")
        result = subprocess.check_output(args, text=True)
        return int(result), out.read_bytes()

    def test_fragmented_stream_matches_native_pages(self):
        cases = [(True, "sgray_8", 300), (False, "black_8", 600), (False, "sgray_8", 203),
                 (False, "black_1", 300), (True, "sgray_8", 150)]
        for apple, kind, dpi in cases:
            data, width, height = cups_document(self.dir/"fixture", apple, kind, pages=2, dpi=dpi, texture=True)
            for quality in [4,5]:
                with self.subTest(apple=apple,kind=kind,dpi=dpi,quality=quality):
                    code, packed = self.compact(data,quality,step=1 if quality == 4 else 1791)
                    self.assertEqual(code, OK)
                    self.assertEqual(packed[:4], b"RaS2")
                    self.assertEqual(struct.unpack_from(">II",packed,4+372),(width,height))
                    self.assertEqual(struct.unpack_from(">I",packed,4+384)[0],8 if dpi == 150 else 1)
                    self.assertEqual(self.cursor(packed,quality),self.cursor(data,quality))
                    self.assertEqual(self.preview(packed,2,quality=quality),self.preview(data,2,quality=quality))

    def test_stream_tiny_pages_and_failures(self):
        small, _, _ = cups_document(self.dir/"flat", True, "sgray_8", gray_chart=True, dpi=600)
        code, packed = self.compact(small,5,step=1)
        self.assertEqual(code,OK)
        self.assertLess(len(packed),8192)
        self.assertEqual(self.preview(packed,1,quality=5),self.preview(small,1,quality=5))
        large, _, _ = cups_document(self.dir/"long",True,"sgray_8",texture=True)
        for bad in [b"",small[:11],small[:43],small[:-1],large[:-1],small+b"x",
                    small[:8]+struct.pack(">I",2)+small[12:]]:
            self.assertEqual(self.compact(bad)[0],BAD)
        self.assertEqual(self.compact(small, mime="image/pwg-raster")[0],BAD)
        self.assertEqual(self.compact(small[:12]+b"\x18\x01"+small[14:])[0],UNSUPPORTED)
        for data in [small,large]:
            self.assertEqual(self.compact(data, cap=1)[0], WRITE_ERROR)

    def test_large_urf_and_pwg_use_bounded_storage(self):
        for apple in [True,False]:
            document, width, height = cups_document(self.dir/"large",apple,"sgray_8",dpi=600,texture="dense")
            self.assertGreater(len(document),11*1024*1024)
            for quality in [4,5]:
                code, compact = self.compact(document,quality,step=4093)
                self.assertEqual(code,OK)
                self.assertLess(len(compact),int(4.5*1024*1024))
                self.assertEqual(self.preview(compact,1,quality=quality),self.preview(document,1,quality=quality))

    def test_known_small_size_preserves_compressed_gray(self):
        source, _, _ = cups_document(self.dir/"stripes",True,"sgray_8",dpi=600,texture=True)
        self.assertLessEqual(len(source),512*1024)
        code, result = self.compact(source,5,keep_gray=True)
        self.assertEqual(code,OK)
        self.assertEqual(struct.unpack_from(">I",result,4+384)[0],8)
        self.assertEqual(result[1800:],source[44:])
        self.assertEqual(self.preview(result,1,quality=5),self.preview(source,1,quality=5))

    def test_preflight_then_single_page_scratch(self):
        for apple in [True, False]:
            with self.subTest(apple=apple):
                data, _, _ = cups_document(self.dir / "multipage", apple, "sgray_8", pages=5, gray=True)
                self.assertEqual(self.convert(data, cap=2 * PAGE_BYTES)[0][0], LIMIT)
                (status, pages), whole = self.convert(data, cap=5 * PAGE_BYTES, quality=5)
                self.assertEqual((status, pages), (OK, 5))
                state, streamed = self.cursor(data, quality=5)
                self.assertEqual(state, (OK, 5, 5))
                self.assertEqual(streamed, whole)
                for page in [1, 3, 5]:
                    metadata, pbm = self.preview(data, page, quality=5)
                    self.assertEqual(metadata[:3], (OK, 5, 5))
                    marks = streamed[(page-1)*PAGE_BYTES + len(HEADER):page*PAGE_BYTES - len(TRAILER)]
                    self.assertEqual(pbm, PBM_HEADER + marks[::-1].translate(REVERSED_BITS))
                self.assertEqual(self.cursor(data[:-1]), ((BAD, 0, 0), b""))
                self.assertEqual(self.cursor(data + b"trailing"), ((BAD, 0, 0), b""))
                self.assertEqual(self.cursor(data, stop_scan=5), ((INTERRUPTED, 0, 0), b""))
                self.assertEqual(self.cursor(data, quality=5, stop_page=3, stop_at=100),
                                 ((INTERRUPTED, 5, 2), whole[:2 * PAGE_BYTES]))

    def test_unknown_count_and_progress_limit(self):
        header = bytearray(32)
        header[:3] = bytes([8, 0, 1])
        struct.pack_into(">III", header, 12, 595, 841, 72)
        page = header + bytes([255, 128]) * 3 + bytes([72, 128])
        unknown = b"UNIRAST\0" + bytes(4)
        self.assertEqual(self.cursor(unknown + page * 4, max_pages=0), ((OK, 4, 0), b""))
        self.assertEqual(self.cursor(unknown + page * 4 + page[:-1]), ((BAD, 0, 0), b""))
        maximum = (2**32 - 1) // PAGE_BYTES
        self.assertEqual(self.cursor(unknown + page * maximum, max_pages=0), ((OK, maximum, 0), b""))
        self.assertEqual(self.cursor(unknown + page * (maximum+1), max_pages=0), ((LIMIT, 0, 0), b""))

    def test_preview_pages_and_errors(self):
        for apple in [True, False]:
            with self.subTest(apple=apple):
                data, _, _ = cups_document(self.dir / "pages", apple, "sgray_8", pages=2, gray=True)
                state, native = self.convert(data)
                self.assertEqual(state, (OK, 2))
                for page in [1, 2]:
                    state, pbm = self.preview(data, page)
                    self.assertEqual(state[:3], (OK, 2, 2))
                    self.assertGreater(state[3], 0)
                    payload = native[(page-1)*PAGE_BYTES + len(HEADER):page*PAGE_BYTES - len(TRAILER)]
                    self.assertEqual(pbm, PBM_HEADER + payload[::-1].translate(REVERSED_BITS))
                self.assertEqual(self.preview(data, 3), ((PAGE_NOT_FOUND, 2, 0, 0), b""))
                self.assertEqual(self.preview(data, 0), ((BAD, 0, 0, 0), b""))
                self.assertEqual(self.preview(data[:-1], 1), ((BAD, 0, 0, 0), b""))
                self.assertEqual(self.preview(data, 2, fail_at=2), ((WRITE_ERROR, 2, 2, 2), PBM_HEADER))
        self.assertEqual(self.preview(b"%PDF-1.6", 1), ((UNSUPPORTED, 0, 0, 0), b""))

    def test_conversion_interrupts_while_indexing_and_writing(self):
        data, _, _ = cups_document(self.dir / "interrupt", False, "sgray_8")
        for limit in [1, 500]:
            state, partial = self.convert(data, stop_at=limit)
            self.assertEqual(state, (INTERRUPTED, 0))
            self.assertLess(len(partial), PAGE_BYTES)
            if limit == 1:
                self.assertEqual(partial, b"")
            else:
                self.assertTrue(partial.startswith(HEADER))
        self.assertEqual(self.convert(data)[0], (OK, 1))

    def test_libcups_writers(self):
        previous = None
        for apple, kind in [(False, "sgray_8"), (True, "sgray_8"), (False, "black_1"),
                            (False, "sgray_1"), (False, "black_8")]:
            with self.subTest(apple=apple, kind=kind):
                data, w, h = cups_document(self.dir / "fixture", apple, kind, pages=2)
                state, prn = self.convert(data)
                self.assertEqual(state, (OK, 2))
                self.assertEqual(len(prn), 2 * PAGE_BYTES)
                if previous is not None:
                    self.assertEqual(previous, prn)
                previous = prn
                dest_height = NATIVE_WIDTH * h // w
                top = (NATIVE_HEIGHT - dest_height) // 2
                for n in range(2):
                    page = prn[n * PAGE_BYTES:(n + 1) * PAGE_BYTES]
                    self.assertTrue(page.startswith(HEADER) and page.endswith(TRAILER))
                    self.assertTrue(pixel(page, 300, top + dest_height * (n + 1) // 5 + 5))
                    self.assertFalse(pixel(page, 300, top + dest_height * (n + 1) // 5 - 5))
                    self.assertFalse(pixel(page, 50, top + dest_height * (n + 1) // 5 + 5))
                    self.assertFalse(pixel(page, 300, 0))
                self.assertEqual(self.convert(data, cap=PAGE_BYTES)[0], (LIMIT, 0))
                self.assertEqual(self.convert(data, length=len(data)-1)[0], (BAD, 1))

    def test_halftone(self):
        data, _, _ = cups_document(self.dir / "gray", True, "sgray_8", dpi=600, gray=True)
        state, prn = self.convert(data)
        self.assertEqual(state, (OK, 1))
        self.assertEqual(sum(pixel(prn, x, y) for x in range(240, 244) for y in range(540, 544)), 8)

    def test_photo_screen_and_resolution(self):
        for apple in [True, False]:
            for dpi in ([300, 600] if apple else [203, 300, 600]):
                with self.subTest(apple=apple, dpi=dpi):
                    data, w, h = cups_document(self.dir / "chart", apple, "sgray_8", dpi=dpi, gray_chart=True)
                    (state, pages), normal = self.convert(data)
                    self.assertEqual((state, pages), (OK, 1))
                    (state, pages), high = self.convert(data, quality=5)
                    self.assertEqual((state, pages), (OK, 1))
                    self.assertNotEqual(normal, high)
                    self.assertEqual(len(high), PAGE_BYTES)
                    self.assertTrue(high.startswith(HEADER) and high.endswith(TRAILER))
                    stats, pbm = self.preview(data, 1, quality=5)
                    self.assertEqual(stats[:3], (OK, 1, 1))
                    self.assertEqual(pbm, PBM_HEADER + high[len(HEADER):-len(TRAILER)][::-1].translate(REVERSED_BITS))
                    page_height = NATIVE_WIDTH * h // w
                    top = (NATIVE_HEIGHT - page_height) // 2
                    for y in (0, top - 1, top + page_height, NATIVE_HEIGHT - 1):
                        self.assertFalse(any(pixel(high, x, y) for x in range(NATIVE_WIDTH)))
                    conventional, photo = set(), set()
                    for gray in range(256):
                        x0 = (2 * (gray % 16) + 1) * NATIVE_WIDTH // 32
                        y0 = top + (2 * (gray // 16) + 1) * page_height // 32
                        dots = tile_dots(high, x0, y0)
                        self.assertEqual(dots, round((255 - gray) * 256 / 255))
                        conventional.add(tile_dots(normal, x0, y0))
                        photo.add(dots)
                    self.assertEqual((len(conventional), len(photo)), (17, 256))

    def test_short_and_invalid_groups(self):
        # One unknown-count URF A4 page at 72 dpi, white remainder marker 128.
        w, h = 595, 841
        header = bytearray(32)
        header[0:3] = bytes([8, 0, 1])
        struct.pack_into(">III", header, 12, w, h, 72)
        start = b"UNIRAST\0" + bytes(4) + header
        rows = bytes([255, 128]) * 3 + bytes([h-769, 128])
        valid = start + rows
        self.assertEqual(self.convert(valid)[0], (OK, 1))
        self.assertEqual(self.convert(valid + header + rows)[0], (OK, 2))
        self.assertEqual(self.convert(valid, cap=PAGE_BYTES-1)[0], (LIMIT, 0))
        for data in [valid[:-1], start + bytes([255, 128]) * 4, valid + b"trailing",
                     start + bytes([0, 127, 2]) * 20,
                     b"UNIRAST\0" + struct.pack(">I", 2) + header + rows]:
            with self.subTest(prefix=data[-3:]):
                self.assertEqual(self.convert(data)[0][0], BAD)
        rgb = bytearray(valid)
        rgb[12:14] = bytes([24, 1])
        self.assertEqual(self.convert(rgb)[0], (UNSUPPORTED, 0))
        self.assertEqual(self.convert(b"%PDF-1.6")[0], (UNSUPPORTED, 0))
        if Path("/dev/full").exists():
            self.assertEqual(self.convert(valid, dest=Path("/dev/full"))[0][0], WRITE_ERROR)

    def test_short_block_and_physical_read_error(self):
        document, width, height = cups_document(self.dir / "blocks", True, "sgray_8", dpi=72)
        row = bytearray([0])
        for start in range(0, width, 128):
            units = min(128, width - start)
            row += bytes([257 - units if units > 1 else 0]) + bytes(units)
        data = document[:44] + row * height
        self.assertEqual(self.convert(data)[0], (OK, 1))
        self.assertEqual(self.convert(data[:4100], length=len(data)), ((BAD, 0), b""))
        # On Linux a directory opens for reading, then the actual read fails with EISDIR.
        if os.name == "posix" and Path("/proc/self").exists():
            output = self.dir / "read-error.prn"
            status = subprocess.check_output([self.program, self.dir, output, "0", "8192",
                                              str(PAGE_BYTES)], text=True)
            self.assertEqual(tuple(map(int, status.split())), (READ_ERROR, 0))
            self.assertEqual(output.read_bytes(), b"")


if __name__ == "__main__":
    unittest.main()
