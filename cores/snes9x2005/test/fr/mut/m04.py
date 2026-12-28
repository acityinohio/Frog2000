import sys; p=sys.argv[1]; s=open(p).read()
# hflip: no reversal in fr_paint
s=s.replace("fr_put(d, fr_rev(fr_lda(bp + 4)), c->pal);\n         fr_put(d + 4, fr_rev(fr_lda(bp)), c->pal);","fr_put(d, fr_lda(bp + 4), c->pal);\n         fr_put(d + 4, fr_lda(bp), c->pal);",1); open(p,'w').write(s)
