import sys; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# backdrop fixed colour of the next line
assert "const uint32_t fy = FixedColourAt(y);" in s
s=s.replace("const uint32_t fy = FixedColourAt(y);","const uint32_t fy = FixedColourAt(y < 238 ? y + 1 : y);",1); open(p,'w').write(s)
