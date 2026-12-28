import sys; p=sys.argv[1]; s=open(p).read()
# backdrop math without a sub screen: empty lanes of a mixed word show the plain backdrop
s=s.replace("const uint32_t bd = k->bdf;","const uint32_t bd = k->back;",1); open(p,"w").write(s)
