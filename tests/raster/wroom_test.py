"""Verify the single-volume WROOM raster profile. Run under Linux with libcups."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
from test_raster_convert import cups_document, ROOT

with tempfile.TemporaryDirectory() as name:
    temp = Path(name)
    firmware = ROOT / "firmware/U8Spooler"
    common = [os.environ.get("CXX","c++"), "-std=c++17","-O2","-Wall","-Wextra","-Werror",
              "-I"+str(firmware),"-I"+str(ROOT/"firmware/driver"),firmware/"raster_convert.cpp"]
    stream,preview = temp/"compact",temp/"preview"
    subprocess.run(common+["-DU8_TEST_WROOM4",firmware/"raster_stream.cpp",ROOT/"tests/raster/stream.cpp","-o",stream], check=True)
    subprocess.run(common+[firmware/"preview.cpp",ROOT/"tests/raster/preview.cpp","-o",preview],check=True)
    source,packed = temp/"input",temp/"packed"
    def bitmap(path,page,quality):
        output = temp / "page.pbm"
        result = subprocess.check_output([preview,path,output,"0",str(path.stat().st_size),str(page),"0",str(quality)])
        assert result.split()[:3] == [b"0",b"2",b"2"]
        return output.read_bytes()
    for apple,kind,dpi in [(True,"sgray_8",150),(True,"sgray_8",300),(True,"sgray_8",600),
                           (False,"black_1",600),(False,"black_8",300),(False,"sgray_8",203)]:
        cups_document(source,apple,kind,pages=2,dpi=dpi,texture=True)
        for quality in [4,5]:
            result = subprocess.check_output([stream,source,packed,str(quality),"131","1048576",
                                              "image/urf" if apple else "image/pwg-raster"],
                                             env={**os.environ,"U8_TEST_BORROW":"1"})
            assert result.strip() == b"0"
            assert packed.stat().st_size <= 1024*1024
            assert struct.unpack_from(">I",packed.read_bytes(),4+276) == (203,)
            for page in [1,2]:
                assert bitmap(source,page,quality) == bitmap(packed,page,quality), (apple,kind,dpi,quality,page)
    print("24 WROOM A4 bitmaps match the original renderer, including two-page, BW and grayscale sources.")
