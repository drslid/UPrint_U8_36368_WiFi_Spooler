"""Verify a PWG captured by the browser against libcups 2 and the production firmware.

Set U8_PHOTO_SOURCE and U8_PHOTO_PWG to absolute paths when running node test.cjs,
then run python3 tests/browser/verify_photo_pwg.py <captured.pwg> on Linux with C++17.
"""
import ctypes as C
import ctypes.util
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def cups_rows(path):
    lib = C.CDLL(ctypes.util.find_library("cups") or "libcups.so.2")
    def api(name, result, *args):
        function = getattr(lib, name)
        function.argtypes, function.restype = args, result
        return function
    pointer = C.c_void_p
    open_raster = api("cupsRasterOpen", pointer, C.c_int, C.c_int)
    read_header = api("cupsRasterReadHeader2", C.c_uint, pointer, pointer)
    read_pixels = api("cupsRasterReadPixels", C.c_uint, pointer, pointer, C.c_uint)
    close = api("cupsRasterClose", None, pointer)
    with path.open("rb") as f:
        raster = open_raster(f.fileno(), 0)
        assert raster
        try:
            header = C.create_string_buffer(1796)
            assert read_header(raster, header)
            width, height = struct.unpack_from("=II", header, 372)
            stride, order, space = struct.unpack_from("=III", header, 392)
            assert (width, height, stride, order, space) == (1678, 2374, 210, 0, 3)
            data = C.create_string_buffer(stride * height)
            assert read_pixels(raster, data, len(data)) == len(data)
            assert not read_header(raster, header)
            return data.raw, width, height, stride
        finally:
            close(raster)


def verify(path, temp):
    root = Path(__file__).resolve().parents[2]
    firmware = root / "firmware/U8Spooler"
    common = ["c++", "-std=c++17", "-O2", "-I"+str(firmware),
              "-I"+str(root/"firmware/driver"), firmware/"raster_convert.cpp"]
    subprocess.run(common + [root/"tests/raster/convert.cpp", "-o", temp/"convert"], check=True)
    subprocess.run(common + [firmware/"preview.cpp", root/"tests/raster/preview.cpp",
                             "-o", temp/"preview"], check=True)
    size = str(path.stat().st_size)
    out = subprocess.check_output([temp/"convert", path, temp/"output.prn", "0", size, "470291"], text=True)
    assert out.split() == ["0","1"]
    out = subprocess.check_output([temp/"preview", path, temp/"output.pbm", "0", size, "1","0","5"], text=True)
    assert out.split()[:3] == ["0","1","1"]
    pbm = (temp/"output.pbm").read_bytes()
    prn = (temp/"output.prn").read_bytes()
    header = b"P4\n1616 2328\n"
    assert len(prn) == 470291 and len(pbm) == len(header)+202*2328 and pbm.startswith(header)
    bit_reverse = bytes(int(f"{n:08b}"[::-1], 2) for n in range(256))
    assert prn[28:-7][::-1].translate(bit_reverse) == pbm[len(header):]

    data, width, height, stride = cups_rows(path)
    fit_height = 1616 * height // width
    top = (2328-fit_height)//2
    native = bytearray(202 * 2328)
    x_map = [(2*x+1)*width//(2*1616) for x in range(1616)]
    for y in range(fit_height):
        source_row = (2*y+1)*height//(2*fit_height)*stride
        target_row = (top+y)*202
        for x, sx in enumerate(x_map):
            if data[source_row+sx//8] & (128 >> (sx%8)):
                native[target_row+x//8] |= 128 >> (x%8)
    assert header+native == pbm
    print(f"OK: libcups and both C6 render paths agree pixel for pixel; {size} bytes, A4, 203 dpi.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as output:
        verify(Path(sys.argv[1]).resolve(), Path(output))
