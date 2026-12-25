"""psprecomp's iofilemgr.c for the PS2: direct_read.py <iofilemgr.c> <out.c>
A read goes straight to the program's memory instead of through a buffer as large as itself, for which there may be no
room; and while the disc is slow, the program's other threads go on (rt_read in main.c), and so when a place in the file is looked for (rt_seek). The file itself stays as it is; if it changes so that this no longer fits, the build stops here."""
import sys
s = open(sys.argv[1]).read()
a = s.index("static void hle_Read(void) {"); b = s.index("\n}\n", a)
f = s[a:b]
for old, new in (("uint8_t *tmp = (uint8_t *)malloc(size);", "uint8_t *const place = psp_mem_ptr(dst, size), *tmp = place ? place : (uint8_t *)malloc(size);"),
                 ("if (got && psp_mem_write_block(", "if (got && !place && psp_mem_write_block("),
                 ("fread(tmp, 1, size, h->f)", "rt_read(tmp, size, h->f)"),
                 ("free(tmp);", "if (!place) free(tmp);")):
    assert f.count(old) == 1, old
    f = f.replace(old, new)
assert s.count("long pos = ftell(h->f);") == 1
s = s.replace("long pos = ftell(h->f);", "long pos = rt_tell(h->f);")
assert s.count("else fclose(h->f);") == 1
s = s.replace("else fclose(h->f);", "else { rt_closing(h->f); fclose(h->f); }")
assert s.count("if (fseek(h->f, (long)(int64_t)off, w) != 0)") == 1
s = s.replace("if (fseek(h->f, (long)(int64_t)off, w) != 0)", "if (rt_seek(h->f, (long)(int64_t)off, w) != 0)")
s = s.replace('#include <stdio.h>', '#include <stdio.h>\nextern size_t rt_read(void *, size_t, FILE *);\nextern int rt_seek(FILE *, long, int);\nextern void rt_closing(FILE *);\nextern long rt_tell(FILE *);', 1); a = s.index("static void hle_Read(void) {"); b = s.index("\n}\n", a)
assert "rt_read(void" in s
open(sys.argv[2], "w").write(s[:a] + f + s[b:])
