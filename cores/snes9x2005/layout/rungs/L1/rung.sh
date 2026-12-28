# layout/rungs/L1: the shipped step without the Super FX block translator (0026, 0031).  Order file, placement and pads are the
# shipped ones: 0026 pads what it adds to whole cache ways, so every executed line keeps its place (README "The ladder").
RUNG_DEFS=$(printf '%s\n' "$SHIPPED_DEFS" | sed 's/ -DGSU_JIT[A-Z0-9_]*\(=[0-9]*\)\{0,1\}//g; s/ -DGSU_RUN_SIZE=[0-9]*//')
RUNG_TWO=1
RUNG_SKIP="0026- 0031-"
