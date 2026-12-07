import zipfile, sys

p = r"uploads\261206104920-3DAdventure.jar"
z = zipfile.ZipFile(p)
names = z.namelist()
print("entries:", len(names))
for n in names[:60]:
    i = z.getinfo(n)
    print(f"  {n}  {i.file_size} -> {i.compress_size} method={i.compress_type}")
print("--- MANIFEST:")
for n in names:
    if n.upper().startswith("META-INF/MANIFEST"):
        print(z.read(n).decode("utf-8", "replace"))
