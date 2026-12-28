/* torture.S: trampolines that trash every caller-saved register (incl. $gp, $at) around a call */
	.set	noreorder
	.set	noat
	.option	pic0
	.text
	.globl	torture_orig
	.globl	torture_tramp
	.globl	__wrap_fx_computeScreenPointers
	.align	2
torture_common:
	addiu	$sp, $sp, -32
	sw	$ra, 28($sp)
	sw	$at, 24($sp)
	lui	$t0, 0xdead
	ori	$t0, $t0, 0x0010
	lui	$t1, 0xdeae
	ori	$t1, $t1, 0x0011
	lui	$t2, 0xdeaf
	ori	$t2, $t2, 0x0012
	lui	$t3, 0xdeb0
	ori	$t3, $t3, 0x0013
	lui	$t4, 0xdeb1
	ori	$t4, $t4, 0x0014
	lui	$t5, 0xdeb2
	ori	$t5, $t5, 0x0015
	lui	$t6, 0xdeb3
	ori	$t6, $t6, 0x0016
	lui	$t7, 0xdeb4
	ori	$t7, $t7, 0x0017
	lui	$t8, 0xdeb5
	ori	$t8, $t8, 0x0018
	lui	$t9, 0xdeb6
	ori	$t9, $t9, 0x0019
	lui	$v0, 0xdeb7
	ori	$v0, $v0, 0x001a
	lui	$v1, 0xdeb8
	ori	$v1, $v1, 0x001b
	lui	$a0, 0xdeb9
	ori	$a0, $a0, 0x001c
	lui	$a1, 0xdeba
	ori	$a1, $a1, 0x001d
	lui	$a2, 0xdebb
	ori	$a2, $a2, 0x001e
	lui	$a3, 0xdebc
	ori	$a3, $a3, 0x001f
	lui	$gp, 0x5a5a
	lui	$at, 0xa5a5
	lw	$at, 24($sp)
	lui	$t9, %hi(torture_orig)
	addiu	$t9, $t9, %lo(torture_orig)
	addu	$t9, $t9, $at
	lw	$t9, 0($t9)
	jalr	$t9
	nop
	lui	$t0, 0xdead
	ori	$t0, $t0, 0x0020
	lui	$t1, 0xdeae
	ori	$t1, $t1, 0x0021
	lui	$t2, 0xdeaf
	ori	$t2, $t2, 0x0022
	lui	$t3, 0xdeb0
	ori	$t3, $t3, 0x0023
	lui	$t4, 0xdeb1
	ori	$t4, $t4, 0x0024
	lui	$t5, 0xdeb2
	ori	$t5, $t5, 0x0025
	lui	$t6, 0xdeb3
	ori	$t6, $t6, 0x0026
	lui	$t7, 0xdeb4
	ori	$t7, $t7, 0x0027
	lui	$t8, 0xdeb5
	ori	$t8, $t8, 0x0028
	lui	$t9, 0xdeb6
	ori	$t9, $t9, 0x0029
	lui	$v0, 0xdeb7
	ori	$v0, $v0, 0x002a
	lui	$v1, 0xdeb8
	ori	$v1, $v1, 0x002b
	lui	$a0, 0xdeb9
	ori	$a0, $a0, 0x002c
	lui	$a1, 0xdeba
	ori	$a1, $a1, 0x002d
	lui	$a2, 0xdebb
	ori	$a2, $a2, 0x002e
	lui	$a3, 0xdebc
	ori	$a3, $a3, 0x002f
	lui	$gp, 0x5a5a
	lui	$at, 0xa5a5
	lw	$ra, 28($sp)
	jr	$ra
	addiu	$sp, $sp, 32
tramp_0:
	b	torture_common
	addiu	$at, $zero, 0
tramp_1:
	b	torture_common
	addiu	$at, $zero, 4
tramp_2:
	b	torture_common
	addiu	$at, $zero, 8
tramp_3:
	b	torture_common
	addiu	$at, $zero, 12
tramp_4:
	b	torture_common
	addiu	$at, $zero, 16
tramp_5:
	b	torture_common
	addiu	$at, $zero, 20
tramp_6:
	b	torture_common
	addiu	$at, $zero, 24
tramp_7:
	b	torture_common
	addiu	$at, $zero, 28
tramp_8:
	b	torture_common
	addiu	$at, $zero, 32
tramp_9:
	b	torture_common
	addiu	$at, $zero, 36
tramp_10:
	b	torture_common
	addiu	$at, $zero, 40
tramp_11:
	b	torture_common
	addiu	$at, $zero, 44
tramp_12:
	b	torture_common
	addiu	$at, $zero, 48
tramp_13:
	b	torture_common
	addiu	$at, $zero, 52
tramp_14:
	b	torture_common
	addiu	$at, $zero, 56
tramp_15:
	b	torture_common
	addiu	$at, $zero, 60
tramp_16:
	b	torture_common
	addiu	$at, $zero, 64
tramp_17:
	b	torture_common
	addiu	$at, $zero, 68
tramp_18:
	b	torture_common
	addiu	$at, $zero, 72
tramp_19:
	b	torture_common
	addiu	$at, $zero, 76
tramp_20:
	b	torture_common
	addiu	$at, $zero, 80
tramp_21:
	b	torture_common
	addiu	$at, $zero, 84
tramp_22:
	b	torture_common
	addiu	$at, $zero, 88
tramp_23:
	b	torture_common
	addiu	$at, $zero, 92
tramp_24:
	b	torture_common
	addiu	$at, $zero, 96
tramp_25:
	b	torture_common
	addiu	$at, $zero, 100
tramp_26:
	b	torture_common
	addiu	$at, $zero, 104
tramp_27:
	b	torture_common
	addiu	$at, $zero, 108
tramp_28:
	b	torture_common
	addiu	$at, $zero, 112
tramp_29:
	b	torture_common
	addiu	$at, $zero, 116
tramp_30:
	b	torture_common
	addiu	$at, $zero, 120
tramp_31:
	b	torture_common
	addiu	$at, $zero, 124
tramp_32:
	b	torture_common
	addiu	$at, $zero, 128
tramp_33:
	b	torture_common
	addiu	$at, $zero, 132
tramp_34:
	b	torture_common
	addiu	$at, $zero, 136
tramp_35:
	b	torture_common
	addiu	$at, $zero, 140
tramp_36:
	b	torture_common
	addiu	$at, $zero, 144
tramp_37:
	b	torture_common
	addiu	$at, $zero, 148
tramp_38:
	b	torture_common
	addiu	$at, $zero, 152
tramp_39:
	b	torture_common
	addiu	$at, $zero, 156
tramp_40:
	b	torture_common
	addiu	$at, $zero, 160
tramp_41:
	b	torture_common
	addiu	$at, $zero, 164
tramp_42:
	b	torture_common
	addiu	$at, $zero, 168
tramp_43:
	b	torture_common
	addiu	$at, $zero, 172
tramp_44:
	b	torture_common
	addiu	$at, $zero, 176
tramp_45:
	b	torture_common
	addiu	$at, $zero, 180
tramp_46:
	b	torture_common
	addiu	$at, $zero, 184
tramp_47:
	b	torture_common
	addiu	$at, $zero, 188
tramp_48:
	b	torture_common
	addiu	$at, $zero, 192
tramp_49:
	b	torture_common
	addiu	$at, $zero, 196
tramp_50:
	b	torture_common
	addiu	$at, $zero, 200
tramp_51:
	b	torture_common
	addiu	$at, $zero, 204
tramp_52:
	b	torture_common
	addiu	$at, $zero, 208
tramp_53:
	b	torture_common
	addiu	$at, $zero, 212
tramp_54:
	b	torture_common
	addiu	$at, $zero, 216
tramp_55:
	b	torture_common
	addiu	$at, $zero, 220
tramp_56:
	b	torture_common
	addiu	$at, $zero, 224
tramp_57:
	b	torture_common
	addiu	$at, $zero, 228
tramp_58:
	b	torture_common
	addiu	$at, $zero, 232
tramp_59:
	b	torture_common
	addiu	$at, $zero, 236
tramp_60:
	b	torture_common
	addiu	$at, $zero, 240
tramp_61:
	b	torture_common
	addiu	$at, $zero, 244
tramp_62:
	b	torture_common
	addiu	$at, $zero, 248
tramp_63:
	b	torture_common
	addiu	$at, $zero, 252
tramp_64:
	b	torture_common
	addiu	$at, $zero, 256
tramp_65:
	b	torture_common
	addiu	$at, $zero, 260
tramp_66:
	b	torture_common
	addiu	$at, $zero, 264
tramp_67:
	b	torture_common
	addiu	$at, $zero, 268
tramp_68:
	b	torture_common
	addiu	$at, $zero, 272
tramp_69:
	b	torture_common
	addiu	$at, $zero, 276
tramp_70:
	b	torture_common
	addiu	$at, $zero, 280
tramp_71:
	b	torture_common
	addiu	$at, $zero, 284
tramp_72:
	b	torture_common
	addiu	$at, $zero, 288
tramp_73:
	b	torture_common
	addiu	$at, $zero, 292
tramp_74:
	b	torture_common
	addiu	$at, $zero, 296
tramp_75:
	b	torture_common
	addiu	$at, $zero, 300
tramp_76:
	b	torture_common
	addiu	$at, $zero, 304
tramp_77:
	b	torture_common
	addiu	$at, $zero, 308
tramp_78:
	b	torture_common
	addiu	$at, $zero, 312
tramp_79:
	b	torture_common
	addiu	$at, $zero, 316
tramp_80:
	b	torture_common
	addiu	$at, $zero, 320
tramp_81:
	b	torture_common
	addiu	$at, $zero, 324
tramp_82:
	b	torture_common
	addiu	$at, $zero, 328
tramp_83:
	b	torture_common
	addiu	$at, $zero, 332
tramp_84:
	b	torture_common
	addiu	$at, $zero, 336
tramp_85:
	b	torture_common
	addiu	$at, $zero, 340
tramp_86:
	b	torture_common
	addiu	$at, $zero, 344
tramp_87:
	b	torture_common
	addiu	$at, $zero, 348
tramp_88:
	b	torture_common
	addiu	$at, $zero, 352
tramp_89:
	b	torture_common
	addiu	$at, $zero, 356
tramp_90:
	b	torture_common
	addiu	$at, $zero, 360
tramp_91:
	b	torture_common
	addiu	$at, $zero, 364
tramp_92:
	b	torture_common
	addiu	$at, $zero, 368
tramp_93:
	b	torture_common
	addiu	$at, $zero, 372
tramp_94:
	b	torture_common
	addiu	$at, $zero, 376
tramp_95:
	b	torture_common
	addiu	$at, $zero, 380
tramp_96:
	b	torture_common
	addiu	$at, $zero, 384
tramp_97:
	b	torture_common
	addiu	$at, $zero, 388
tramp_98:
	b	torture_common
	addiu	$at, $zero, 392
tramp_99:
	b	torture_common
	addiu	$at, $zero, 396
tramp_100:
	b	torture_common
	addiu	$at, $zero, 400
tramp_101:
	b	torture_common
	addiu	$at, $zero, 404
tramp_102:
	b	torture_common
	addiu	$at, $zero, 408
tramp_103:
	b	torture_common
	addiu	$at, $zero, 412
tramp_104:
	b	torture_common
	addiu	$at, $zero, 416
tramp_105:
	b	torture_common
	addiu	$at, $zero, 420
tramp_106:
	b	torture_common
	addiu	$at, $zero, 424
tramp_107:
	b	torture_common
	addiu	$at, $zero, 428
tramp_108:
	b	torture_common
	addiu	$at, $zero, 432
tramp_109:
	b	torture_common
	addiu	$at, $zero, 436
tramp_110:
	b	torture_common
	addiu	$at, $zero, 440
tramp_111:
	b	torture_common
	addiu	$at, $zero, 444
tramp_112:
	b	torture_common
	addiu	$at, $zero, 448
tramp_113:
	b	torture_common
	addiu	$at, $zero, 452
tramp_114:
	b	torture_common
	addiu	$at, $zero, 456
tramp_115:
	b	torture_common
	addiu	$at, $zero, 460
tramp_116:
	b	torture_common
	addiu	$at, $zero, 464
tramp_117:
	b	torture_common
	addiu	$at, $zero, 468
tramp_118:
	b	torture_common
	addiu	$at, $zero, 472
tramp_119:
	b	torture_common
	addiu	$at, $zero, 476
tramp_120:
	b	torture_common
	addiu	$at, $zero, 480
tramp_121:
	b	torture_common
	addiu	$at, $zero, 484
tramp_122:
	b	torture_common
	addiu	$at, $zero, 488
tramp_123:
	b	torture_common
	addiu	$at, $zero, 492
tramp_124:
	b	torture_common
	addiu	$at, $zero, 496
tramp_125:
	b	torture_common
	addiu	$at, $zero, 500
tramp_126:
	b	torture_common
	addiu	$at, $zero, 504
tramp_127:
	b	torture_common
	addiu	$at, $zero, 508
tramp_128:
	b	torture_common
	addiu	$at, $zero, 512
tramp_129:
	b	torture_common
	addiu	$at, $zero, 516
tramp_130:
	b	torture_common
	addiu	$at, $zero, 520
tramp_131:
	b	torture_common
	addiu	$at, $zero, 524
tramp_132:
	b	torture_common
	addiu	$at, $zero, 528
tramp_133:
	b	torture_common
	addiu	$at, $zero, 532
tramp_134:
	b	torture_common
	addiu	$at, $zero, 536
tramp_135:
	b	torture_common
	addiu	$at, $zero, 540
tramp_136:
	b	torture_common
	addiu	$at, $zero, 544
tramp_137:
	b	torture_common
	addiu	$at, $zero, 548
tramp_138:
	b	torture_common
	addiu	$at, $zero, 552
tramp_139:
	b	torture_common
	addiu	$at, $zero, 556
tramp_140:
	b	torture_common
	addiu	$at, $zero, 560
tramp_141:
	b	torture_common
	addiu	$at, $zero, 564
tramp_142:
	b	torture_common
	addiu	$at, $zero, 568
tramp_143:
	b	torture_common
	addiu	$at, $zero, 572
tramp_144:
	b	torture_common
	addiu	$at, $zero, 576
tramp_145:
	b	torture_common
	addiu	$at, $zero, 580
tramp_146:
	b	torture_common
	addiu	$at, $zero, 584
tramp_147:
	b	torture_common
	addiu	$at, $zero, 588
tramp_148:
	b	torture_common
	addiu	$at, $zero, 592
tramp_149:
	b	torture_common
	addiu	$at, $zero, 596
tramp_150:
	b	torture_common
	addiu	$at, $zero, 600
tramp_151:
	b	torture_common
	addiu	$at, $zero, 604
tramp_152:
	b	torture_common
	addiu	$at, $zero, 608
tramp_153:
	b	torture_common
	addiu	$at, $zero, 612
tramp_154:
	b	torture_common
	addiu	$at, $zero, 616
tramp_155:
	b	torture_common
	addiu	$at, $zero, 620
tramp_156:
	b	torture_common
	addiu	$at, $zero, 624
tramp_157:
	b	torture_common
	addiu	$at, $zero, 628
tramp_158:
	b	torture_common
	addiu	$at, $zero, 632
tramp_159:
	b	torture_common
	addiu	$at, $zero, 636
tramp_160:
	b	torture_common
	addiu	$at, $zero, 640
tramp_161:
	b	torture_common
	addiu	$at, $zero, 644
tramp_162:
	b	torture_common
	addiu	$at, $zero, 648
tramp_163:
	b	torture_common
	addiu	$at, $zero, 652
tramp_164:
	b	torture_common
	addiu	$at, $zero, 656
tramp_165:
	b	torture_common
	addiu	$at, $zero, 660
tramp_166:
	b	torture_common
	addiu	$at, $zero, 664
tramp_167:
	b	torture_common
	addiu	$at, $zero, 668
tramp_168:
	b	torture_common
	addiu	$at, $zero, 672
tramp_169:
	b	torture_common
	addiu	$at, $zero, 676
tramp_170:
	b	torture_common
	addiu	$at, $zero, 680
tramp_171:
	b	torture_common
	addiu	$at, $zero, 684
tramp_172:
	b	torture_common
	addiu	$at, $zero, 688
tramp_173:
	b	torture_common
	addiu	$at, $zero, 692
tramp_174:
	b	torture_common
	addiu	$at, $zero, 696
tramp_175:
	b	torture_common
	addiu	$at, $zero, 700
tramp_176:
	b	torture_common
	addiu	$at, $zero, 704
tramp_177:
	b	torture_common
	addiu	$at, $zero, 708
tramp_178:
	b	torture_common
	addiu	$at, $zero, 712
tramp_179:
	b	torture_common
	addiu	$at, $zero, 716
tramp_180:
	b	torture_common
	addiu	$at, $zero, 720
tramp_181:
	b	torture_common
	addiu	$at, $zero, 724
tramp_182:
	b	torture_common
	addiu	$at, $zero, 728
tramp_183:
	b	torture_common
	addiu	$at, $zero, 732
tramp_184:
	b	torture_common
	addiu	$at, $zero, 736
tramp_185:
	b	torture_common
	addiu	$at, $zero, 740
tramp_186:
	b	torture_common
	addiu	$at, $zero, 744
tramp_187:
	b	torture_common
	addiu	$at, $zero, 748
tramp_188:
	b	torture_common
	addiu	$at, $zero, 752
tramp_189:
	b	torture_common
	addiu	$at, $zero, 756
tramp_190:
	b	torture_common
	addiu	$at, $zero, 760
tramp_191:
	b	torture_common
	addiu	$at, $zero, 764
tramp_192:
	b	torture_common
	addiu	$at, $zero, 768
tramp_193:
	b	torture_common
	addiu	$at, $zero, 772
tramp_194:
	b	torture_common
	addiu	$at, $zero, 776
tramp_195:
	b	torture_common
	addiu	$at, $zero, 780
tramp_196:
	b	torture_common
	addiu	$at, $zero, 784
tramp_197:
	b	torture_common
	addiu	$at, $zero, 788
tramp_198:
	b	torture_common
	addiu	$at, $zero, 792
tramp_199:
	b	torture_common
	addiu	$at, $zero, 796
tramp_200:
	b	torture_common
	addiu	$at, $zero, 800
tramp_201:
	b	torture_common
	addiu	$at, $zero, 804
tramp_202:
	b	torture_common
	addiu	$at, $zero, 808
tramp_203:
	b	torture_common
	addiu	$at, $zero, 812
tramp_204:
	b	torture_common
	addiu	$at, $zero, 816
tramp_205:
	b	torture_common
	addiu	$at, $zero, 820
tramp_206:
	b	torture_common
	addiu	$at, $zero, 824
tramp_207:
	b	torture_common
	addiu	$at, $zero, 828
tramp_208:
	b	torture_common
	addiu	$at, $zero, 832
tramp_209:
	b	torture_common
	addiu	$at, $zero, 836
tramp_210:
	b	torture_common
	addiu	$at, $zero, 840
tramp_211:
	b	torture_common
	addiu	$at, $zero, 844
tramp_212:
	b	torture_common
	addiu	$at, $zero, 848
tramp_213:
	b	torture_common
	addiu	$at, $zero, 852
tramp_214:
	b	torture_common
	addiu	$at, $zero, 856
tramp_215:
	b	torture_common
	addiu	$at, $zero, 860
tramp_216:
	b	torture_common
	addiu	$at, $zero, 864
tramp_217:
	b	torture_common
	addiu	$at, $zero, 868
tramp_218:
	b	torture_common
	addiu	$at, $zero, 872
tramp_219:
	b	torture_common
	addiu	$at, $zero, 876
tramp_220:
	b	torture_common
	addiu	$at, $zero, 880
tramp_221:
	b	torture_common
	addiu	$at, $zero, 884
tramp_222:
	b	torture_common
	addiu	$at, $zero, 888
tramp_223:
	b	torture_common
	addiu	$at, $zero, 892
tramp_224:
	b	torture_common
	addiu	$at, $zero, 896
tramp_225:
	b	torture_common
	addiu	$at, $zero, 900
tramp_226:
	b	torture_common
	addiu	$at, $zero, 904
tramp_227:
	b	torture_common
	addiu	$at, $zero, 908
tramp_228:
	b	torture_common
	addiu	$at, $zero, 912
tramp_229:
	b	torture_common
	addiu	$at, $zero, 916
tramp_230:
	b	torture_common
	addiu	$at, $zero, 920
tramp_231:
	b	torture_common
	addiu	$at, $zero, 924
tramp_232:
	b	torture_common
	addiu	$at, $zero, 928
tramp_233:
	b	torture_common
	addiu	$at, $zero, 932
tramp_234:
	b	torture_common
	addiu	$at, $zero, 936
tramp_235:
	b	torture_common
	addiu	$at, $zero, 940
tramp_236:
	b	torture_common
	addiu	$at, $zero, 944
tramp_237:
	b	torture_common
	addiu	$at, $zero, 948
tramp_238:
	b	torture_common
	addiu	$at, $zero, 952
tramp_239:
	b	torture_common
	addiu	$at, $zero, 956
tramp_240:
	b	torture_common
	addiu	$at, $zero, 960
tramp_241:
	b	torture_common
	addiu	$at, $zero, 964
tramp_242:
	b	torture_common
	addiu	$at, $zero, 968
tramp_243:
	b	torture_common
	addiu	$at, $zero, 972
tramp_244:
	b	torture_common
	addiu	$at, $zero, 976
tramp_245:
	b	torture_common
	addiu	$at, $zero, 980
tramp_246:
	b	torture_common
	addiu	$at, $zero, 984
tramp_247:
	b	torture_common
	addiu	$at, $zero, 988
tramp_248:
	b	torture_common
	addiu	$at, $zero, 992
tramp_249:
	b	torture_common
	addiu	$at, $zero, 996
tramp_250:
	b	torture_common
	addiu	$at, $zero, 1000
tramp_251:
	b	torture_common
	addiu	$at, $zero, 1004
tramp_252:
	b	torture_common
	addiu	$at, $zero, 1008
tramp_253:
	b	torture_common
	addiu	$at, $zero, 1012
tramp_254:
	b	torture_common
	addiu	$at, $zero, 1016
tramp_255:
	b	torture_common
	addiu	$at, $zero, 1020
tramp_256:
	b	torture_common
	addiu	$at, $zero, 1024
tramp_257:
	b	torture_common
	addiu	$at, $zero, 1028
tramp_258:
	b	torture_common
	addiu	$at, $zero, 1032
tramp_259:
	b	torture_common
	addiu	$at, $zero, 1036
tramp_260:
	b	torture_common
	addiu	$at, $zero, 1040
tramp_261:
	b	torture_common
	addiu	$at, $zero, 1044
tramp_262:
	b	torture_common
	addiu	$at, $zero, 1048
tramp_263:
	b	torture_common
	addiu	$at, $zero, 1052
tramp_264:
	b	torture_common
	addiu	$at, $zero, 1056
tramp_265:
	b	torture_common
	addiu	$at, $zero, 1060
tramp_266:
	b	torture_common
	addiu	$at, $zero, 1064
tramp_267:
	b	torture_common
	addiu	$at, $zero, 1068
tramp_268:
	b	torture_common
	addiu	$at, $zero, 1072
tramp_269:
	b	torture_common
	addiu	$at, $zero, 1076
tramp_270:
	b	torture_common
	addiu	$at, $zero, 1080
tramp_271:
	b	torture_common
	addiu	$at, $zero, 1084
tramp_272:
	b	torture_common
	addiu	$at, $zero, 1088
tramp_273:
	b	torture_common
	addiu	$at, $zero, 1092
tramp_274:
	b	torture_common
	addiu	$at, $zero, 1096
tramp_275:
	b	torture_common
	addiu	$at, $zero, 1100
tramp_276:
	b	torture_common
	addiu	$at, $zero, 1104
tramp_277:
	b	torture_common
	addiu	$at, $zero, 1108
tramp_278:
	b	torture_common
	addiu	$at, $zero, 1112
tramp_279:
	b	torture_common
	addiu	$at, $zero, 1116
tramp_280:
	b	torture_common
	addiu	$at, $zero, 1120
tramp_281:
	b	torture_common
	addiu	$at, $zero, 1124
tramp_282:
	b	torture_common
	addiu	$at, $zero, 1128
tramp_283:
	b	torture_common
	addiu	$at, $zero, 1132
tramp_284:
	b	torture_common
	addiu	$at, $zero, 1136
tramp_285:
	b	torture_common
	addiu	$at, $zero, 1140
tramp_286:
	b	torture_common
	addiu	$at, $zero, 1144
tramp_287:
	b	torture_common
	addiu	$at, $zero, 1148
tramp_288:
	b	torture_common
	addiu	$at, $zero, 1152
tramp_289:
	b	torture_common
	addiu	$at, $zero, 1156
tramp_290:
	b	torture_common
	addiu	$at, $zero, 1160
tramp_291:
	b	torture_common
	addiu	$at, $zero, 1164
tramp_292:
	b	torture_common
	addiu	$at, $zero, 1168
tramp_293:
	b	torture_common
	addiu	$at, $zero, 1172
tramp_294:
	b	torture_common
	addiu	$at, $zero, 1176
tramp_295:
	b	torture_common
	addiu	$at, $zero, 1180
tramp_296:
	b	torture_common
	addiu	$at, $zero, 1184
tramp_297:
	b	torture_common
	addiu	$at, $zero, 1188
tramp_298:
	b	torture_common
	addiu	$at, $zero, 1192
tramp_299:
	b	torture_common
	addiu	$at, $zero, 1196
tramp_300:
	b	torture_common
	addiu	$at, $zero, 1200
tramp_301:
	b	torture_common
	addiu	$at, $zero, 1204
tramp_302:
	b	torture_common
	addiu	$at, $zero, 1208
tramp_303:
	b	torture_common
	addiu	$at, $zero, 1212
tramp_304:
	b	torture_common
	addiu	$at, $zero, 1216
tramp_305:
	b	torture_common
	addiu	$at, $zero, 1220
tramp_306:
	b	torture_common
	addiu	$at, $zero, 1224
tramp_307:
	b	torture_common
	addiu	$at, $zero, 1228
tramp_308:
	b	torture_common
	addiu	$at, $zero, 1232
tramp_309:
	b	torture_common
	addiu	$at, $zero, 1236
tramp_310:
	b	torture_common
	addiu	$at, $zero, 1240
tramp_311:
	b	torture_common
	addiu	$at, $zero, 1244
tramp_312:
	b	torture_common
	addiu	$at, $zero, 1248
tramp_313:
	b	torture_common
	addiu	$at, $zero, 1252
tramp_314:
	b	torture_common
	addiu	$at, $zero, 1256
tramp_315:
	b	torture_common
	addiu	$at, $zero, 1260
tramp_316:
	b	torture_common
	addiu	$at, $zero, 1264
tramp_317:
	b	torture_common
	addiu	$at, $zero, 1268
tramp_318:
	b	torture_common
	addiu	$at, $zero, 1272
tramp_319:
	b	torture_common
	addiu	$at, $zero, 1276
tramp_320:
	b	torture_common
	addiu	$at, $zero, 1280
tramp_321:
	b	torture_common
	addiu	$at, $zero, 1284
tramp_322:
	b	torture_common
	addiu	$at, $zero, 1288
tramp_323:
	b	torture_common
	addiu	$at, $zero, 1292
tramp_324:
	b	torture_common
	addiu	$at, $zero, 1296
tramp_325:
	b	torture_common
	addiu	$at, $zero, 1300
tramp_326:
	b	torture_common
	addiu	$at, $zero, 1304
tramp_327:
	b	torture_common
	addiu	$at, $zero, 1308
tramp_328:
	b	torture_common
	addiu	$at, $zero, 1312
tramp_329:
	b	torture_common
	addiu	$at, $zero, 1316
tramp_330:
	b	torture_common
	addiu	$at, $zero, 1320
tramp_331:
	b	torture_common
	addiu	$at, $zero, 1324
tramp_332:
	b	torture_common
	addiu	$at, $zero, 1328
tramp_333:
	b	torture_common
	addiu	$at, $zero, 1332
tramp_334:
	b	torture_common
	addiu	$at, $zero, 1336
tramp_335:
	b	torture_common
	addiu	$at, $zero, 1340
tramp_336:
	b	torture_common
	addiu	$at, $zero, 1344
tramp_337:
	b	torture_common
	addiu	$at, $zero, 1348
tramp_338:
	b	torture_common
	addiu	$at, $zero, 1352
tramp_339:
	b	torture_common
	addiu	$at, $zero, 1356
tramp_340:
	b	torture_common
	addiu	$at, $zero, 1360
tramp_341:
	b	torture_common
	addiu	$at, $zero, 1364
tramp_342:
	b	torture_common
	addiu	$at, $zero, 1368
tramp_343:
	b	torture_common
	addiu	$at, $zero, 1372
tramp_344:
	b	torture_common
	addiu	$at, $zero, 1376
tramp_345:
	b	torture_common
	addiu	$at, $zero, 1380
tramp_346:
	b	torture_common
	addiu	$at, $zero, 1384
tramp_347:
	b	torture_common
	addiu	$at, $zero, 1388
tramp_348:
	b	torture_common
	addiu	$at, $zero, 1392
tramp_349:
	b	torture_common
	addiu	$at, $zero, 1396
tramp_350:
	b	torture_common
	addiu	$at, $zero, 1400
tramp_351:
	b	torture_common
	addiu	$at, $zero, 1404
tramp_352:
	b	torture_common
	addiu	$at, $zero, 1408
tramp_353:
	b	torture_common
	addiu	$at, $zero, 1412
tramp_354:
	b	torture_common
	addiu	$at, $zero, 1416
tramp_355:
	b	torture_common
	addiu	$at, $zero, 1420
tramp_356:
	b	torture_common
	addiu	$at, $zero, 1424
tramp_357:
	b	torture_common
	addiu	$at, $zero, 1428
tramp_358:
	b	torture_common
	addiu	$at, $zero, 1432
tramp_359:
	b	torture_common
	addiu	$at, $zero, 1436
tramp_360:
	b	torture_common
	addiu	$at, $zero, 1440
tramp_361:
	b	torture_common
	addiu	$at, $zero, 1444
tramp_362:
	b	torture_common
	addiu	$at, $zero, 1448
tramp_363:
	b	torture_common
	addiu	$at, $zero, 1452
tramp_364:
	b	torture_common
	addiu	$at, $zero, 1456
tramp_365:
	b	torture_common
	addiu	$at, $zero, 1460
tramp_366:
	b	torture_common
	addiu	$at, $zero, 1464
tramp_367:
	b	torture_common
	addiu	$at, $zero, 1468
tramp_368:
	b	torture_common
	addiu	$at, $zero, 1472
tramp_369:
	b	torture_common
	addiu	$at, $zero, 1476
tramp_370:
	b	torture_common
	addiu	$at, $zero, 1480
tramp_371:
	b	torture_common
	addiu	$at, $zero, 1484
tramp_372:
	b	torture_common
	addiu	$at, $zero, 1488
tramp_373:
	b	torture_common
	addiu	$at, $zero, 1492
tramp_374:
	b	torture_common
	addiu	$at, $zero, 1496
tramp_375:
	b	torture_common
	addiu	$at, $zero, 1500
tramp_376:
	b	torture_common
	addiu	$at, $zero, 1504
tramp_377:
	b	torture_common
	addiu	$at, $zero, 1508
tramp_378:
	b	torture_common
	addiu	$at, $zero, 1512
tramp_379:
	b	torture_common
	addiu	$at, $zero, 1516
tramp_380:
	b	torture_common
	addiu	$at, $zero, 1520
tramp_381:
	b	torture_common
	addiu	$at, $zero, 1524
tramp_382:
	b	torture_common
	addiu	$at, $zero, 1528
tramp_383:
	b	torture_common
	addiu	$at, $zero, 1532
tramp_384:
	b	torture_common
	addiu	$at, $zero, 1536
tramp_385:
	b	torture_common
	addiu	$at, $zero, 1540
tramp_386:
	b	torture_common
	addiu	$at, $zero, 1544
tramp_387:
	b	torture_common
	addiu	$at, $zero, 1548
tramp_388:
	b	torture_common
	addiu	$at, $zero, 1552
tramp_389:
	b	torture_common
	addiu	$at, $zero, 1556
tramp_390:
	b	torture_common
	addiu	$at, $zero, 1560
tramp_391:
	b	torture_common
	addiu	$at, $zero, 1564
tramp_392:
	b	torture_common
	addiu	$at, $zero, 1568
tramp_393:
	b	torture_common
	addiu	$at, $zero, 1572
tramp_394:
	b	torture_common
	addiu	$at, $zero, 1576
tramp_395:
	b	torture_common
	addiu	$at, $zero, 1580
tramp_396:
	b	torture_common
	addiu	$at, $zero, 1584
tramp_397:
	b	torture_common
	addiu	$at, $zero, 1588
tramp_398:
	b	torture_common
	addiu	$at, $zero, 1592
tramp_399:
	b	torture_common
	addiu	$at, $zero, 1596
tramp_400:
	b	torture_common
	addiu	$at, $zero, 1600
tramp_401:
	b	torture_common
	addiu	$at, $zero, 1604
tramp_402:
	b	torture_common
	addiu	$at, $zero, 1608
tramp_403:
	b	torture_common
	addiu	$at, $zero, 1612
tramp_404:
	b	torture_common
	addiu	$at, $zero, 1616
tramp_405:
	b	torture_common
	addiu	$at, $zero, 1620
tramp_406:
	b	torture_common
	addiu	$at, $zero, 1624
tramp_407:
	b	torture_common
	addiu	$at, $zero, 1628
tramp_408:
	b	torture_common
	addiu	$at, $zero, 1632
tramp_409:
	b	torture_common
	addiu	$at, $zero, 1636
tramp_410:
	b	torture_common
	addiu	$at, $zero, 1640
tramp_411:
	b	torture_common
	addiu	$at, $zero, 1644
tramp_412:
	b	torture_common
	addiu	$at, $zero, 1648
tramp_413:
	b	torture_common
	addiu	$at, $zero, 1652
tramp_414:
	b	torture_common
	addiu	$at, $zero, 1656
tramp_415:
	b	torture_common
	addiu	$at, $zero, 1660
tramp_416:
	b	torture_common
	addiu	$at, $zero, 1664
tramp_417:
	b	torture_common
	addiu	$at, $zero, 1668
tramp_418:
	b	torture_common
	addiu	$at, $zero, 1672
tramp_419:
	b	torture_common
	addiu	$at, $zero, 1676
tramp_420:
	b	torture_common
	addiu	$at, $zero, 1680
tramp_421:
	b	torture_common
	addiu	$at, $zero, 1684
tramp_422:
	b	torture_common
	addiu	$at, $zero, 1688
tramp_423:
	b	torture_common
	addiu	$at, $zero, 1692
tramp_424:
	b	torture_common
	addiu	$at, $zero, 1696
tramp_425:
	b	torture_common
	addiu	$at, $zero, 1700
tramp_426:
	b	torture_common
	addiu	$at, $zero, 1704
tramp_427:
	b	torture_common
	addiu	$at, $zero, 1708
tramp_428:
	b	torture_common
	addiu	$at, $zero, 1712
tramp_429:
	b	torture_common
	addiu	$at, $zero, 1716
tramp_430:
	b	torture_common
	addiu	$at, $zero, 1720
tramp_431:
	b	torture_common
	addiu	$at, $zero, 1724
tramp_432:
	b	torture_common
	addiu	$at, $zero, 1728
tramp_433:
	b	torture_common
	addiu	$at, $zero, 1732
tramp_434:
	b	torture_common
	addiu	$at, $zero, 1736
tramp_435:
	b	torture_common
	addiu	$at, $zero, 1740
tramp_436:
	b	torture_common
	addiu	$at, $zero, 1744
tramp_437:
	b	torture_common
	addiu	$at, $zero, 1748
tramp_438:
	b	torture_common
	addiu	$at, $zero, 1752
tramp_439:
	b	torture_common
	addiu	$at, $zero, 1756
tramp_440:
	b	torture_common
	addiu	$at, $zero, 1760
tramp_441:
	b	torture_common
	addiu	$at, $zero, 1764
tramp_442:
	b	torture_common
	addiu	$at, $zero, 1768
tramp_443:
	b	torture_common
	addiu	$at, $zero, 1772
tramp_444:
	b	torture_common
	addiu	$at, $zero, 1776
tramp_445:
	b	torture_common
	addiu	$at, $zero, 1780
tramp_446:
	b	torture_common
	addiu	$at, $zero, 1784
tramp_447:
	b	torture_common
	addiu	$at, $zero, 1788
tramp_448:
	b	torture_common
	addiu	$at, $zero, 1792
tramp_449:
	b	torture_common
	addiu	$at, $zero, 1796
tramp_450:
	b	torture_common
	addiu	$at, $zero, 1800
tramp_451:
	b	torture_common
	addiu	$at, $zero, 1804
tramp_452:
	b	torture_common
	addiu	$at, $zero, 1808
tramp_453:
	b	torture_common
	addiu	$at, $zero, 1812
tramp_454:
	b	torture_common
	addiu	$at, $zero, 1816
tramp_455:
	b	torture_common
	addiu	$at, $zero, 1820
tramp_456:
	b	torture_common
	addiu	$at, $zero, 1824
tramp_457:
	b	torture_common
	addiu	$at, $zero, 1828
tramp_458:
	b	torture_common
	addiu	$at, $zero, 1832
tramp_459:
	b	torture_common
	addiu	$at, $zero, 1836
tramp_460:
	b	torture_common
	addiu	$at, $zero, 1840
tramp_461:
	b	torture_common
	addiu	$at, $zero, 1844
tramp_462:
	b	torture_common
	addiu	$at, $zero, 1848
tramp_463:
	b	torture_common
	addiu	$at, $zero, 1852
tramp_464:
	b	torture_common
	addiu	$at, $zero, 1856
tramp_465:
	b	torture_common
	addiu	$at, $zero, 1860
tramp_466:
	b	torture_common
	addiu	$at, $zero, 1864
tramp_467:
	b	torture_common
	addiu	$at, $zero, 1868
tramp_468:
	b	torture_common
	addiu	$at, $zero, 1872
tramp_469:
	b	torture_common
	addiu	$at, $zero, 1876
tramp_470:
	b	torture_common
	addiu	$at, $zero, 1880
tramp_471:
	b	torture_common
	addiu	$at, $zero, 1884
tramp_472:
	b	torture_common
	addiu	$at, $zero, 1888
tramp_473:
	b	torture_common
	addiu	$at, $zero, 1892
tramp_474:
	b	torture_common
	addiu	$at, $zero, 1896
tramp_475:
	b	torture_common
	addiu	$at, $zero, 1900
tramp_476:
	b	torture_common
	addiu	$at, $zero, 1904
tramp_477:
	b	torture_common
	addiu	$at, $zero, 1908
tramp_478:
	b	torture_common
	addiu	$at, $zero, 1912
tramp_479:
	b	torture_common
	addiu	$at, $zero, 1916
tramp_480:
	b	torture_common
	addiu	$at, $zero, 1920
tramp_481:
	b	torture_common
	addiu	$at, $zero, 1924
tramp_482:
	b	torture_common
	addiu	$at, $zero, 1928
tramp_483:
	b	torture_common
	addiu	$at, $zero, 1932
tramp_484:
	b	torture_common
	addiu	$at, $zero, 1936
tramp_485:
	b	torture_common
	addiu	$at, $zero, 1940
tramp_486:
	b	torture_common
	addiu	$at, $zero, 1944
tramp_487:
	b	torture_common
	addiu	$at, $zero, 1948
tramp_488:
	b	torture_common
	addiu	$at, $zero, 1952
tramp_489:
	b	torture_common
	addiu	$at, $zero, 1956
tramp_490:
	b	torture_common
	addiu	$at, $zero, 1960
tramp_491:
	b	torture_common
	addiu	$at, $zero, 1964
tramp_492:
	b	torture_common
	addiu	$at, $zero, 1968
tramp_493:
	b	torture_common
	addiu	$at, $zero, 1972
tramp_494:
	b	torture_common
	addiu	$at, $zero, 1976
tramp_495:
	b	torture_common
	addiu	$at, $zero, 1980
tramp_496:
	b	torture_common
	addiu	$at, $zero, 1984
tramp_497:
	b	torture_common
	addiu	$at, $zero, 1988
tramp_498:
	b	torture_common
	addiu	$at, $zero, 1992
tramp_499:
	b	torture_common
	addiu	$at, $zero, 1996
tramp_500:
	b	torture_common
	addiu	$at, $zero, 2000
tramp_501:
	b	torture_common
	addiu	$at, $zero, 2004
tramp_502:
	b	torture_common
	addiu	$at, $zero, 2008
tramp_503:
	b	torture_common
	addiu	$at, $zero, 2012
tramp_504:
	b	torture_common
	addiu	$at, $zero, 2016
tramp_505:
	b	torture_common
	addiu	$at, $zero, 2020
tramp_506:
	b	torture_common
	addiu	$at, $zero, 2024
tramp_507:
	b	torture_common
	addiu	$at, $zero, 2028
tramp_508:
	b	torture_common
	addiu	$at, $zero, 2032
tramp_509:
	b	torture_common
	addiu	$at, $zero, 2036
tramp_510:
	b	torture_common
	addiu	$at, $zero, 2040
tramp_511:
	b	torture_common
	addiu	$at, $zero, 2044
tramp_512:
	b	torture_common
	addiu	$at, $zero, 2048
tramp_513:
	b	torture_common
	addiu	$at, $zero, 2052
tramp_514:
	b	torture_common
	addiu	$at, $zero, 2056
tramp_515:
	b	torture_common
	addiu	$at, $zero, 2060
tramp_516:
	b	torture_common
	addiu	$at, $zero, 2064
tramp_517:
	b	torture_common
	addiu	$at, $zero, 2068
tramp_518:
	b	torture_common
	addiu	$at, $zero, 2072
tramp_519:
	b	torture_common
	addiu	$at, $zero, 2076
tramp_520:
	b	torture_common
	addiu	$at, $zero, 2080
tramp_521:
	b	torture_common
	addiu	$at, $zero, 2084
tramp_522:
	b	torture_common
	addiu	$at, $zero, 2088
tramp_523:
	b	torture_common
	addiu	$at, $zero, 2092
tramp_524:
	b	torture_common
	addiu	$at, $zero, 2096
tramp_525:
	b	torture_common
	addiu	$at, $zero, 2100
tramp_526:
	b	torture_common
	addiu	$at, $zero, 2104
tramp_527:
	b	torture_common
	addiu	$at, $zero, 2108
tramp_528:
	b	torture_common
	addiu	$at, $zero, 2112
tramp_529:
	b	torture_common
	addiu	$at, $zero, 2116
tramp_530:
	b	torture_common
	addiu	$at, $zero, 2120
tramp_531:
	b	torture_common
	addiu	$at, $zero, 2124
tramp_532:
	b	torture_common
	addiu	$at, $zero, 2128
tramp_533:
	b	torture_common
	addiu	$at, $zero, 2132
tramp_534:
	b	torture_common
	addiu	$at, $zero, 2136
tramp_535:
	b	torture_common
	addiu	$at, $zero, 2140
tramp_536:
	b	torture_common
	addiu	$at, $zero, 2144
tramp_537:
	b	torture_common
	addiu	$at, $zero, 2148
tramp_538:
	b	torture_common
	addiu	$at, $zero, 2152
tramp_539:
	b	torture_common
	addiu	$at, $zero, 2156
tramp_540:
	b	torture_common
	addiu	$at, $zero, 2160
tramp_541:
	b	torture_common
	addiu	$at, $zero, 2164
tramp_542:
	b	torture_common
	addiu	$at, $zero, 2168
tramp_543:
	b	torture_common
	addiu	$at, $zero, 2172
tramp_544:
	b	torture_common
	addiu	$at, $zero, 2176
tramp_545:
	b	torture_common
	addiu	$at, $zero, 2180
tramp_546:
	b	torture_common
	addiu	$at, $zero, 2184
tramp_547:
	b	torture_common
	addiu	$at, $zero, 2188
tramp_548:
	b	torture_common
	addiu	$at, $zero, 2192
tramp_549:
	b	torture_common
	addiu	$at, $zero, 2196
tramp_550:
	b	torture_common
	addiu	$at, $zero, 2200
tramp_551:
	b	torture_common
	addiu	$at, $zero, 2204
tramp_552:
	b	torture_common
	addiu	$at, $zero, 2208
tramp_553:
	b	torture_common
	addiu	$at, $zero, 2212
tramp_554:
	b	torture_common
	addiu	$at, $zero, 2216
tramp_555:
	b	torture_common
	addiu	$at, $zero, 2220
tramp_556:
	b	torture_common
	addiu	$at, $zero, 2224
tramp_557:
	b	torture_common
	addiu	$at, $zero, 2228
tramp_558:
	b	torture_common
	addiu	$at, $zero, 2232
tramp_559:
	b	torture_common
	addiu	$at, $zero, 2236
tramp_560:
	b	torture_common
	addiu	$at, $zero, 2240
tramp_561:
	b	torture_common
	addiu	$at, $zero, 2244
tramp_562:
	b	torture_common
	addiu	$at, $zero, 2248
tramp_563:
	b	torture_common
	addiu	$at, $zero, 2252
tramp_564:
	b	torture_common
	addiu	$at, $zero, 2256
tramp_565:
	b	torture_common
	addiu	$at, $zero, 2260
tramp_566:
	b	torture_common
	addiu	$at, $zero, 2264
tramp_567:
	b	torture_common
	addiu	$at, $zero, 2268
tramp_568:
	b	torture_common
	addiu	$at, $zero, 2272
tramp_569:
	b	torture_common
	addiu	$at, $zero, 2276
tramp_570:
	b	torture_common
	addiu	$at, $zero, 2280
tramp_571:
	b	torture_common
	addiu	$at, $zero, 2284
tramp_572:
	b	torture_common
	addiu	$at, $zero, 2288
tramp_573:
	b	torture_common
	addiu	$at, $zero, 2292
tramp_574:
	b	torture_common
	addiu	$at, $zero, 2296
tramp_575:
	b	torture_common
	addiu	$at, $zero, 2300
tramp_576:
	b	torture_common
	addiu	$at, $zero, 2304
tramp_577:
	b	torture_common
	addiu	$at, $zero, 2308
tramp_578:
	b	torture_common
	addiu	$at, $zero, 2312
tramp_579:
	b	torture_common
	addiu	$at, $zero, 2316
tramp_580:
	b	torture_common
	addiu	$at, $zero, 2320
tramp_581:
	b	torture_common
	addiu	$at, $zero, 2324
tramp_582:
	b	torture_common
	addiu	$at, $zero, 2328
tramp_583:
	b	torture_common
	addiu	$at, $zero, 2332
tramp_584:
	b	torture_common
	addiu	$at, $zero, 2336
tramp_585:
	b	torture_common
	addiu	$at, $zero, 2340
tramp_586:
	b	torture_common
	addiu	$at, $zero, 2344
tramp_587:
	b	torture_common
	addiu	$at, $zero, 2348
tramp_588:
	b	torture_common
	addiu	$at, $zero, 2352
tramp_589:
	b	torture_common
	addiu	$at, $zero, 2356
tramp_590:
	b	torture_common
	addiu	$at, $zero, 2360
tramp_591:
	b	torture_common
	addiu	$at, $zero, 2364
tramp_592:
	b	torture_common
	addiu	$at, $zero, 2368
tramp_593:
	b	torture_common
	addiu	$at, $zero, 2372
tramp_594:
	b	torture_common
	addiu	$at, $zero, 2376
tramp_595:
	b	torture_common
	addiu	$at, $zero, 2380
tramp_596:
	b	torture_common
	addiu	$at, $zero, 2384
tramp_597:
	b	torture_common
	addiu	$at, $zero, 2388
tramp_598:
	b	torture_common
	addiu	$at, $zero, 2392
tramp_599:
	b	torture_common
	addiu	$at, $zero, 2396
tramp_600:
	b	torture_common
	addiu	$at, $zero, 2400
tramp_601:
	b	torture_common
	addiu	$at, $zero, 2404
tramp_602:
	b	torture_common
	addiu	$at, $zero, 2408
tramp_603:
	b	torture_common
	addiu	$at, $zero, 2412
tramp_604:
	b	torture_common
	addiu	$at, $zero, 2416
tramp_605:
	b	torture_common
	addiu	$at, $zero, 2420
tramp_606:
	b	torture_common
	addiu	$at, $zero, 2424
tramp_607:
	b	torture_common
	addiu	$at, $zero, 2428
tramp_608:
	b	torture_common
	addiu	$at, $zero, 2432
tramp_609:
	b	torture_common
	addiu	$at, $zero, 2436
tramp_610:
	b	torture_common
	addiu	$at, $zero, 2440
tramp_611:
	b	torture_common
	addiu	$at, $zero, 2444
tramp_612:
	b	torture_common
	addiu	$at, $zero, 2448
tramp_613:
	b	torture_common
	addiu	$at, $zero, 2452
tramp_614:
	b	torture_common
	addiu	$at, $zero, 2456
tramp_615:
	b	torture_common
	addiu	$at, $zero, 2460
tramp_616:
	b	torture_common
	addiu	$at, $zero, 2464
tramp_617:
	b	torture_common
	addiu	$at, $zero, 2468
tramp_618:
	b	torture_common
	addiu	$at, $zero, 2472
tramp_619:
	b	torture_common
	addiu	$at, $zero, 2476
tramp_620:
	b	torture_common
	addiu	$at, $zero, 2480
tramp_621:
	b	torture_common
	addiu	$at, $zero, 2484
tramp_622:
	b	torture_common
	addiu	$at, $zero, 2488
tramp_623:
	b	torture_common
	addiu	$at, $zero, 2492
tramp_624:
	b	torture_common
	addiu	$at, $zero, 2496
tramp_625:
	b	torture_common
	addiu	$at, $zero, 2500
tramp_626:
	b	torture_common
	addiu	$at, $zero, 2504
tramp_627:
	b	torture_common
	addiu	$at, $zero, 2508
tramp_628:
	b	torture_common
	addiu	$at, $zero, 2512
tramp_629:
	b	torture_common
	addiu	$at, $zero, 2516
tramp_630:
	b	torture_common
	addiu	$at, $zero, 2520
tramp_631:
	b	torture_common
	addiu	$at, $zero, 2524
tramp_632:
	b	torture_common
	addiu	$at, $zero, 2528
tramp_633:
	b	torture_common
	addiu	$at, $zero, 2532
tramp_634:
	b	torture_common
	addiu	$at, $zero, 2536
tramp_635:
	b	torture_common
	addiu	$at, $zero, 2540
tramp_636:
	b	torture_common
	addiu	$at, $zero, 2544
tramp_637:
	b	torture_common
	addiu	$at, $zero, 2548
tramp_638:
	b	torture_common
	addiu	$at, $zero, 2552
tramp_639:
	b	torture_common
	addiu	$at, $zero, 2556
tramp_640:
	b	torture_common
	addiu	$at, $zero, 2560
tramp_641:
	b	torture_common
	addiu	$at, $zero, 2564
tramp_642:
	b	torture_common
	addiu	$at, $zero, 2568
tramp_643:
	b	torture_common
	addiu	$at, $zero, 2572
tramp_644:
	b	torture_common
	addiu	$at, $zero, 2576
tramp_645:
	b	torture_common
	addiu	$at, $zero, 2580
tramp_646:
	b	torture_common
	addiu	$at, $zero, 2584
tramp_647:
	b	torture_common
	addiu	$at, $zero, 2588
tramp_648:
	b	torture_common
	addiu	$at, $zero, 2592
tramp_649:
	b	torture_common
	addiu	$at, $zero, 2596
tramp_650:
	b	torture_common
	addiu	$at, $zero, 2600
tramp_651:
	b	torture_common
	addiu	$at, $zero, 2604
tramp_652:
	b	torture_common
	addiu	$at, $zero, 2608
tramp_653:
	b	torture_common
	addiu	$at, $zero, 2612
tramp_654:
	b	torture_common
	addiu	$at, $zero, 2616
tramp_655:
	b	torture_common
	addiu	$at, $zero, 2620
tramp_656:
	b	torture_common
	addiu	$at, $zero, 2624
tramp_657:
	b	torture_common
	addiu	$at, $zero, 2628
tramp_658:
	b	torture_common
	addiu	$at, $zero, 2632
tramp_659:
	b	torture_common
	addiu	$at, $zero, 2636
tramp_660:
	b	torture_common
	addiu	$at, $zero, 2640
tramp_661:
	b	torture_common
	addiu	$at, $zero, 2644
tramp_662:
	b	torture_common
	addiu	$at, $zero, 2648
tramp_663:
	b	torture_common
	addiu	$at, $zero, 2652
tramp_664:
	b	torture_common
	addiu	$at, $zero, 2656
tramp_665:
	b	torture_common
	addiu	$at, $zero, 2660
tramp_666:
	b	torture_common
	addiu	$at, $zero, 2664
tramp_667:
	b	torture_common
	addiu	$at, $zero, 2668
tramp_668:
	b	torture_common
	addiu	$at, $zero, 2672
tramp_669:
	b	torture_common
	addiu	$at, $zero, 2676
tramp_670:
	b	torture_common
	addiu	$at, $zero, 2680
tramp_671:
	b	torture_common
	addiu	$at, $zero, 2684
tramp_672:
	b	torture_common
	addiu	$at, $zero, 2688
tramp_673:
	b	torture_common
	addiu	$at, $zero, 2692
tramp_674:
	b	torture_common
	addiu	$at, $zero, 2696
tramp_675:
	b	torture_common
	addiu	$at, $zero, 2700
tramp_676:
	b	torture_common
	addiu	$at, $zero, 2704
tramp_677:
	b	torture_common
	addiu	$at, $zero, 2708
tramp_678:
	b	torture_common
	addiu	$at, $zero, 2712
tramp_679:
	b	torture_common
	addiu	$at, $zero, 2716
tramp_680:
	b	torture_common
	addiu	$at, $zero, 2720
tramp_681:
	b	torture_common
	addiu	$at, $zero, 2724
tramp_682:
	b	torture_common
	addiu	$at, $zero, 2728
tramp_683:
	b	torture_common
	addiu	$at, $zero, 2732
tramp_684:
	b	torture_common
	addiu	$at, $zero, 2736
tramp_685:
	b	torture_common
	addiu	$at, $zero, 2740
tramp_686:
	b	torture_common
	addiu	$at, $zero, 2744
tramp_687:
	b	torture_common
	addiu	$at, $zero, 2748
tramp_688:
	b	torture_common
	addiu	$at, $zero, 2752
tramp_689:
	b	torture_common
	addiu	$at, $zero, 2756
tramp_690:
	b	torture_common
	addiu	$at, $zero, 2760
tramp_691:
	b	torture_common
	addiu	$at, $zero, 2764
tramp_692:
	b	torture_common
	addiu	$at, $zero, 2768
tramp_693:
	b	torture_common
	addiu	$at, $zero, 2772
tramp_694:
	b	torture_common
	addiu	$at, $zero, 2776
tramp_695:
	b	torture_common
	addiu	$at, $zero, 2780
tramp_696:
	b	torture_common
	addiu	$at, $zero, 2784
tramp_697:
	b	torture_common
	addiu	$at, $zero, 2788
tramp_698:
	b	torture_common
	addiu	$at, $zero, 2792
tramp_699:
	b	torture_common
	addiu	$at, $zero, 2796
tramp_700:
	b	torture_common
	addiu	$at, $zero, 2800
tramp_701:
	b	torture_common
	addiu	$at, $zero, 2804
tramp_702:
	b	torture_common
	addiu	$at, $zero, 2808
tramp_703:
	b	torture_common
	addiu	$at, $zero, 2812
tramp_704:
	b	torture_common
	addiu	$at, $zero, 2816
tramp_705:
	b	torture_common
	addiu	$at, $zero, 2820
tramp_706:
	b	torture_common
	addiu	$at, $zero, 2824
tramp_707:
	b	torture_common
	addiu	$at, $zero, 2828
tramp_708:
	b	torture_common
	addiu	$at, $zero, 2832
tramp_709:
	b	torture_common
	addiu	$at, $zero, 2836
tramp_710:
	b	torture_common
	addiu	$at, $zero, 2840
tramp_711:
	b	torture_common
	addiu	$at, $zero, 2844
tramp_712:
	b	torture_common
	addiu	$at, $zero, 2848
tramp_713:
	b	torture_common
	addiu	$at, $zero, 2852
tramp_714:
	b	torture_common
	addiu	$at, $zero, 2856
tramp_715:
	b	torture_common
	addiu	$at, $zero, 2860
tramp_716:
	b	torture_common
	addiu	$at, $zero, 2864
tramp_717:
	b	torture_common
	addiu	$at, $zero, 2868
tramp_718:
	b	torture_common
	addiu	$at, $zero, 2872
tramp_719:
	b	torture_common
	addiu	$at, $zero, 2876
tramp_720:
	b	torture_common
	addiu	$at, $zero, 2880
tramp_721:
	b	torture_common
	addiu	$at, $zero, 2884
tramp_722:
	b	torture_common
	addiu	$at, $zero, 2888
tramp_723:
	b	torture_common
	addiu	$at, $zero, 2892
tramp_724:
	b	torture_common
	addiu	$at, $zero, 2896
tramp_725:
	b	torture_common
	addiu	$at, $zero, 2900
tramp_726:
	b	torture_common
	addiu	$at, $zero, 2904
tramp_727:
	b	torture_common
	addiu	$at, $zero, 2908
tramp_728:
	b	torture_common
	addiu	$at, $zero, 2912
tramp_729:
	b	torture_common
	addiu	$at, $zero, 2916
tramp_730:
	b	torture_common
	addiu	$at, $zero, 2920
tramp_731:
	b	torture_common
	addiu	$at, $zero, 2924
tramp_732:
	b	torture_common
	addiu	$at, $zero, 2928
tramp_733:
	b	torture_common
	addiu	$at, $zero, 2932
tramp_734:
	b	torture_common
	addiu	$at, $zero, 2936
tramp_735:
	b	torture_common
	addiu	$at, $zero, 2940
tramp_736:
	b	torture_common
	addiu	$at, $zero, 2944
tramp_737:
	b	torture_common
	addiu	$at, $zero, 2948
tramp_738:
	b	torture_common
	addiu	$at, $zero, 2952
tramp_739:
	b	torture_common
	addiu	$at, $zero, 2956
tramp_740:
	b	torture_common
	addiu	$at, $zero, 2960
tramp_741:
	b	torture_common
	addiu	$at, $zero, 2964
tramp_742:
	b	torture_common
	addiu	$at, $zero, 2968
tramp_743:
	b	torture_common
	addiu	$at, $zero, 2972
tramp_744:
	b	torture_common
	addiu	$at, $zero, 2976
tramp_745:
	b	torture_common
	addiu	$at, $zero, 2980
tramp_746:
	b	torture_common
	addiu	$at, $zero, 2984
tramp_747:
	b	torture_common
	addiu	$at, $zero, 2988
tramp_748:
	b	torture_common
	addiu	$at, $zero, 2992
tramp_749:
	b	torture_common
	addiu	$at, $zero, 2996
tramp_750:
	b	torture_common
	addiu	$at, $zero, 3000
tramp_751:
	b	torture_common
	addiu	$at, $zero, 3004
tramp_752:
	b	torture_common
	addiu	$at, $zero, 3008
tramp_753:
	b	torture_common
	addiu	$at, $zero, 3012
tramp_754:
	b	torture_common
	addiu	$at, $zero, 3016
tramp_755:
	b	torture_common
	addiu	$at, $zero, 3020
tramp_756:
	b	torture_common
	addiu	$at, $zero, 3024
tramp_757:
	b	torture_common
	addiu	$at, $zero, 3028
tramp_758:
	b	torture_common
	addiu	$at, $zero, 3032
tramp_759:
	b	torture_common
	addiu	$at, $zero, 3036
tramp_760:
	b	torture_common
	addiu	$at, $zero, 3040
tramp_761:
	b	torture_common
	addiu	$at, $zero, 3044
tramp_762:
	b	torture_common
	addiu	$at, $zero, 3048
tramp_763:
	b	torture_common
	addiu	$at, $zero, 3052
tramp_764:
	b	torture_common
	addiu	$at, $zero, 3056
tramp_765:
	b	torture_common
	addiu	$at, $zero, 3060
tramp_766:
	b	torture_common
	addiu	$at, $zero, 3064
tramp_767:
	b	torture_common
	addiu	$at, $zero, 3068
tramp_768:
	b	torture_common
	addiu	$at, $zero, 3072
tramp_769:
	b	torture_common
	addiu	$at, $zero, 3076
tramp_770:
	b	torture_common
	addiu	$at, $zero, 3080
tramp_771:
	b	torture_common
	addiu	$at, $zero, 3084
tramp_772:
	b	torture_common
	addiu	$at, $zero, 3088
tramp_773:
	b	torture_common
	addiu	$at, $zero, 3092
tramp_774:
	b	torture_common
	addiu	$at, $zero, 3096
tramp_775:
	b	torture_common
	addiu	$at, $zero, 3100
tramp_776:
	b	torture_common
	addiu	$at, $zero, 3104
tramp_777:
	b	torture_common
	addiu	$at, $zero, 3108
tramp_778:
	b	torture_common
	addiu	$at, $zero, 3112
tramp_779:
	b	torture_common
	addiu	$at, $zero, 3116
tramp_780:
	b	torture_common
	addiu	$at, $zero, 3120
tramp_781:
	b	torture_common
	addiu	$at, $zero, 3124
tramp_782:
	b	torture_common
	addiu	$at, $zero, 3128
tramp_783:
	b	torture_common
	addiu	$at, $zero, 3132
tramp_784:
	b	torture_common
	addiu	$at, $zero, 3136
tramp_785:
	b	torture_common
	addiu	$at, $zero, 3140
tramp_786:
	b	torture_common
	addiu	$at, $zero, 3144
tramp_787:
	b	torture_common
	addiu	$at, $zero, 3148
tramp_788:
	b	torture_common
	addiu	$at, $zero, 3152
tramp_789:
	b	torture_common
	addiu	$at, $zero, 3156
tramp_790:
	b	torture_common
	addiu	$at, $zero, 3160
tramp_791:
	b	torture_common
	addiu	$at, $zero, 3164
tramp_792:
	b	torture_common
	addiu	$at, $zero, 3168
tramp_793:
	b	torture_common
	addiu	$at, $zero, 3172
tramp_794:
	b	torture_common
	addiu	$at, $zero, 3176
tramp_795:
	b	torture_common
	addiu	$at, $zero, 3180
tramp_796:
	b	torture_common
	addiu	$at, $zero, 3184
tramp_797:
	b	torture_common
	addiu	$at, $zero, 3188
tramp_798:
	b	torture_common
	addiu	$at, $zero, 3192
tramp_799:
	b	torture_common
	addiu	$at, $zero, 3196
tramp_800:
	b	torture_common
	addiu	$at, $zero, 3200
tramp_801:
	b	torture_common
	addiu	$at, $zero, 3204
tramp_802:
	b	torture_common
	addiu	$at, $zero, 3208
tramp_803:
	b	torture_common
	addiu	$at, $zero, 3212
tramp_804:
	b	torture_common
	addiu	$at, $zero, 3216
tramp_805:
	b	torture_common
	addiu	$at, $zero, 3220
tramp_806:
	b	torture_common
	addiu	$at, $zero, 3224
tramp_807:
	b	torture_common
	addiu	$at, $zero, 3228
tramp_808:
	b	torture_common
	addiu	$at, $zero, 3232
tramp_809:
	b	torture_common
	addiu	$at, $zero, 3236
tramp_810:
	b	torture_common
	addiu	$at, $zero, 3240
tramp_811:
	b	torture_common
	addiu	$at, $zero, 3244
tramp_812:
	b	torture_common
	addiu	$at, $zero, 3248
tramp_813:
	b	torture_common
	addiu	$at, $zero, 3252
tramp_814:
	b	torture_common
	addiu	$at, $zero, 3256
tramp_815:
	b	torture_common
	addiu	$at, $zero, 3260
tramp_816:
	b	torture_common
	addiu	$at, $zero, 3264
tramp_817:
	b	torture_common
	addiu	$at, $zero, 3268
tramp_818:
	b	torture_common
	addiu	$at, $zero, 3272
tramp_819:
	b	torture_common
	addiu	$at, $zero, 3276
tramp_820:
	b	torture_common
	addiu	$at, $zero, 3280
tramp_821:
	b	torture_common
	addiu	$at, $zero, 3284
tramp_822:
	b	torture_common
	addiu	$at, $zero, 3288
tramp_823:
	b	torture_common
	addiu	$at, $zero, 3292
tramp_824:
	b	torture_common
	addiu	$at, $zero, 3296
tramp_825:
	b	torture_common
	addiu	$at, $zero, 3300
tramp_826:
	b	torture_common
	addiu	$at, $zero, 3304
tramp_827:
	b	torture_common
	addiu	$at, $zero, 3308
tramp_828:
	b	torture_common
	addiu	$at, $zero, 3312
tramp_829:
	b	torture_common
	addiu	$at, $zero, 3316
tramp_830:
	b	torture_common
	addiu	$at, $zero, 3320
tramp_831:
	b	torture_common
	addiu	$at, $zero, 3324
tramp_832:
	b	torture_common
	addiu	$at, $zero, 3328
tramp_833:
	b	torture_common
	addiu	$at, $zero, 3332
tramp_834:
	b	torture_common
	addiu	$at, $zero, 3336
tramp_835:
	b	torture_common
	addiu	$at, $zero, 3340
tramp_836:
	b	torture_common
	addiu	$at, $zero, 3344
tramp_837:
	b	torture_common
	addiu	$at, $zero, 3348
tramp_838:
	b	torture_common
	addiu	$at, $zero, 3352
tramp_839:
	b	torture_common
	addiu	$at, $zero, 3356
tramp_840:
	b	torture_common
	addiu	$at, $zero, 3360
tramp_841:
	b	torture_common
	addiu	$at, $zero, 3364
tramp_842:
	b	torture_common
	addiu	$at, $zero, 3368
tramp_843:
	b	torture_common
	addiu	$at, $zero, 3372
tramp_844:
	b	torture_common
	addiu	$at, $zero, 3376
tramp_845:
	b	torture_common
	addiu	$at, $zero, 3380
tramp_846:
	b	torture_common
	addiu	$at, $zero, 3384
tramp_847:
	b	torture_common
	addiu	$at, $zero, 3388
tramp_848:
	b	torture_common
	addiu	$at, $zero, 3392
tramp_849:
	b	torture_common
	addiu	$at, $zero, 3396
tramp_850:
	b	torture_common
	addiu	$at, $zero, 3400
tramp_851:
	b	torture_common
	addiu	$at, $zero, 3404
tramp_852:
	b	torture_common
	addiu	$at, $zero, 3408
tramp_853:
	b	torture_common
	addiu	$at, $zero, 3412
tramp_854:
	b	torture_common
	addiu	$at, $zero, 3416
tramp_855:
	b	torture_common
	addiu	$at, $zero, 3420
tramp_856:
	b	torture_common
	addiu	$at, $zero, 3424
tramp_857:
	b	torture_common
	addiu	$at, $zero, 3428
tramp_858:
	b	torture_common
	addiu	$at, $zero, 3432
tramp_859:
	b	torture_common
	addiu	$at, $zero, 3436
tramp_860:
	b	torture_common
	addiu	$at, $zero, 3440
tramp_861:
	b	torture_common
	addiu	$at, $zero, 3444
tramp_862:
	b	torture_common
	addiu	$at, $zero, 3448
tramp_863:
	b	torture_common
	addiu	$at, $zero, 3452
tramp_864:
	b	torture_common
	addiu	$at, $zero, 3456
tramp_865:
	b	torture_common
	addiu	$at, $zero, 3460
tramp_866:
	b	torture_common
	addiu	$at, $zero, 3464
tramp_867:
	b	torture_common
	addiu	$at, $zero, 3468
tramp_868:
	b	torture_common
	addiu	$at, $zero, 3472
tramp_869:
	b	torture_common
	addiu	$at, $zero, 3476
tramp_870:
	b	torture_common
	addiu	$at, $zero, 3480
tramp_871:
	b	torture_common
	addiu	$at, $zero, 3484
tramp_872:
	b	torture_common
	addiu	$at, $zero, 3488
tramp_873:
	b	torture_common
	addiu	$at, $zero, 3492
tramp_874:
	b	torture_common
	addiu	$at, $zero, 3496
tramp_875:
	b	torture_common
	addiu	$at, $zero, 3500
tramp_876:
	b	torture_common
	addiu	$at, $zero, 3504
tramp_877:
	b	torture_common
	addiu	$at, $zero, 3508
tramp_878:
	b	torture_common
	addiu	$at, $zero, 3512
tramp_879:
	b	torture_common
	addiu	$at, $zero, 3516
tramp_880:
	b	torture_common
	addiu	$at, $zero, 3520
tramp_881:
	b	torture_common
	addiu	$at, $zero, 3524
tramp_882:
	b	torture_common
	addiu	$at, $zero, 3528
tramp_883:
	b	torture_common
	addiu	$at, $zero, 3532
tramp_884:
	b	torture_common
	addiu	$at, $zero, 3536
tramp_885:
	b	torture_common
	addiu	$at, $zero, 3540
tramp_886:
	b	torture_common
	addiu	$at, $zero, 3544
tramp_887:
	b	torture_common
	addiu	$at, $zero, 3548
tramp_888:
	b	torture_common
	addiu	$at, $zero, 3552
tramp_889:
	b	torture_common
	addiu	$at, $zero, 3556
tramp_890:
	b	torture_common
	addiu	$at, $zero, 3560
tramp_891:
	b	torture_common
	addiu	$at, $zero, 3564
tramp_892:
	b	torture_common
	addiu	$at, $zero, 3568
tramp_893:
	b	torture_common
	addiu	$at, $zero, 3572
tramp_894:
	b	torture_common
	addiu	$at, $zero, 3576
tramp_895:
	b	torture_common
	addiu	$at, $zero, 3580
tramp_896:
	b	torture_common
	addiu	$at, $zero, 3584
tramp_897:
	b	torture_common
	addiu	$at, $zero, 3588
tramp_898:
	b	torture_common
	addiu	$at, $zero, 3592
tramp_899:
	b	torture_common
	addiu	$at, $zero, 3596
tramp_900:
	b	torture_common
	addiu	$at, $zero, 3600
tramp_901:
	b	torture_common
	addiu	$at, $zero, 3604
tramp_902:
	b	torture_common
	addiu	$at, $zero, 3608
tramp_903:
	b	torture_common
	addiu	$at, $zero, 3612
tramp_904:
	b	torture_common
	addiu	$at, $zero, 3616
tramp_905:
	b	torture_common
	addiu	$at, $zero, 3620
tramp_906:
	b	torture_common
	addiu	$at, $zero, 3624
tramp_907:
	b	torture_common
	addiu	$at, $zero, 3628
tramp_908:
	b	torture_common
	addiu	$at, $zero, 3632
tramp_909:
	b	torture_common
	addiu	$at, $zero, 3636
tramp_910:
	b	torture_common
	addiu	$at, $zero, 3640
tramp_911:
	b	torture_common
	addiu	$at, $zero, 3644
tramp_912:
	b	torture_common
	addiu	$at, $zero, 3648
tramp_913:
	b	torture_common
	addiu	$at, $zero, 3652
tramp_914:
	b	torture_common
	addiu	$at, $zero, 3656
tramp_915:
	b	torture_common
	addiu	$at, $zero, 3660
tramp_916:
	b	torture_common
	addiu	$at, $zero, 3664
tramp_917:
	b	torture_common
	addiu	$at, $zero, 3668
tramp_918:
	b	torture_common
	addiu	$at, $zero, 3672
tramp_919:
	b	torture_common
	addiu	$at, $zero, 3676
tramp_920:
	b	torture_common
	addiu	$at, $zero, 3680
tramp_921:
	b	torture_common
	addiu	$at, $zero, 3684
tramp_922:
	b	torture_common
	addiu	$at, $zero, 3688
tramp_923:
	b	torture_common
	addiu	$at, $zero, 3692
tramp_924:
	b	torture_common
	addiu	$at, $zero, 3696
tramp_925:
	b	torture_common
	addiu	$at, $zero, 3700
tramp_926:
	b	torture_common
	addiu	$at, $zero, 3704
tramp_927:
	b	torture_common
	addiu	$at, $zero, 3708
tramp_928:
	b	torture_common
	addiu	$at, $zero, 3712
tramp_929:
	b	torture_common
	addiu	$at, $zero, 3716
tramp_930:
	b	torture_common
	addiu	$at, $zero, 3720
tramp_931:
	b	torture_common
	addiu	$at, $zero, 3724
tramp_932:
	b	torture_common
	addiu	$at, $zero, 3728
tramp_933:
	b	torture_common
	addiu	$at, $zero, 3732
tramp_934:
	b	torture_common
	addiu	$at, $zero, 3736
tramp_935:
	b	torture_common
	addiu	$at, $zero, 3740
tramp_936:
	b	torture_common
	addiu	$at, $zero, 3744
tramp_937:
	b	torture_common
	addiu	$at, $zero, 3748
tramp_938:
	b	torture_common
	addiu	$at, $zero, 3752
tramp_939:
	b	torture_common
	addiu	$at, $zero, 3756
tramp_940:
	b	torture_common
	addiu	$at, $zero, 3760
tramp_941:
	b	torture_common
	addiu	$at, $zero, 3764
tramp_942:
	b	torture_common
	addiu	$at, $zero, 3768
tramp_943:
	b	torture_common
	addiu	$at, $zero, 3772
tramp_944:
	b	torture_common
	addiu	$at, $zero, 3776
tramp_945:
	b	torture_common
	addiu	$at, $zero, 3780
tramp_946:
	b	torture_common
	addiu	$at, $zero, 3784
tramp_947:
	b	torture_common
	addiu	$at, $zero, 3788
tramp_948:
	b	torture_common
	addiu	$at, $zero, 3792
tramp_949:
	b	torture_common
	addiu	$at, $zero, 3796
tramp_950:
	b	torture_common
	addiu	$at, $zero, 3800
tramp_951:
	b	torture_common
	addiu	$at, $zero, 3804
tramp_952:
	b	torture_common
	addiu	$at, $zero, 3808
tramp_953:
	b	torture_common
	addiu	$at, $zero, 3812
tramp_954:
	b	torture_common
	addiu	$at, $zero, 3816
tramp_955:
	b	torture_common
	addiu	$at, $zero, 3820
tramp_956:
	b	torture_common
	addiu	$at, $zero, 3824
tramp_957:
	b	torture_common
	addiu	$at, $zero, 3828
tramp_958:
	b	torture_common
	addiu	$at, $zero, 3832
tramp_959:
	b	torture_common
	addiu	$at, $zero, 3836
tramp_960:
	b	torture_common
	addiu	$at, $zero, 3840
tramp_961:
	b	torture_common
	addiu	$at, $zero, 3844
tramp_962:
	b	torture_common
	addiu	$at, $zero, 3848
tramp_963:
	b	torture_common
	addiu	$at, $zero, 3852
tramp_964:
	b	torture_common
	addiu	$at, $zero, 3856
tramp_965:
	b	torture_common
	addiu	$at, $zero, 3860
tramp_966:
	b	torture_common
	addiu	$at, $zero, 3864
tramp_967:
	b	torture_common
	addiu	$at, $zero, 3868
tramp_968:
	b	torture_common
	addiu	$at, $zero, 3872
tramp_969:
	b	torture_common
	addiu	$at, $zero, 3876
tramp_970:
	b	torture_common
	addiu	$at, $zero, 3880
tramp_971:
	b	torture_common
	addiu	$at, $zero, 3884
tramp_972:
	b	torture_common
	addiu	$at, $zero, 3888
tramp_973:
	b	torture_common
	addiu	$at, $zero, 3892
tramp_974:
	b	torture_common
	addiu	$at, $zero, 3896
tramp_975:
	b	torture_common
	addiu	$at, $zero, 3900
tramp_976:
	b	torture_common
	addiu	$at, $zero, 3904
tramp_977:
	b	torture_common
	addiu	$at, $zero, 3908
tramp_978:
	b	torture_common
	addiu	$at, $zero, 3912
tramp_979:
	b	torture_common
	addiu	$at, $zero, 3916
tramp_980:
	b	torture_common
	addiu	$at, $zero, 3920
tramp_981:
	b	torture_common
	addiu	$at, $zero, 3924
tramp_982:
	b	torture_common
	addiu	$at, $zero, 3928
tramp_983:
	b	torture_common
	addiu	$at, $zero, 3932
tramp_984:
	b	torture_common
	addiu	$at, $zero, 3936
tramp_985:
	b	torture_common
	addiu	$at, $zero, 3940
tramp_986:
	b	torture_common
	addiu	$at, $zero, 3944
tramp_987:
	b	torture_common
	addiu	$at, $zero, 3948
tramp_988:
	b	torture_common
	addiu	$at, $zero, 3952
tramp_989:
	b	torture_common
	addiu	$at, $zero, 3956
tramp_990:
	b	torture_common
	addiu	$at, $zero, 3960
tramp_991:
	b	torture_common
	addiu	$at, $zero, 3964
tramp_992:
	b	torture_common
	addiu	$at, $zero, 3968
tramp_993:
	b	torture_common
	addiu	$at, $zero, 3972
tramp_994:
	b	torture_common
	addiu	$at, $zero, 3976
tramp_995:
	b	torture_common
	addiu	$at, $zero, 3980
tramp_996:
	b	torture_common
	addiu	$at, $zero, 3984
tramp_997:
	b	torture_common
	addiu	$at, $zero, 3988
tramp_998:
	b	torture_common
	addiu	$at, $zero, 3992
tramp_999:
	b	torture_common
	addiu	$at, $zero, 3996
tramp_1000:
	b	torture_common
	addiu	$at, $zero, 4000
tramp_1001:
	b	torture_common
	addiu	$at, $zero, 4004
tramp_1002:
	b	torture_common
	addiu	$at, $zero, 4008
tramp_1003:
	b	torture_common
	addiu	$at, $zero, 4012
tramp_1004:
	b	torture_common
	addiu	$at, $zero, 4016
tramp_1005:
	b	torture_common
	addiu	$at, $zero, 4020
tramp_1006:
	b	torture_common
	addiu	$at, $zero, 4024
tramp_1007:
	b	torture_common
	addiu	$at, $zero, 4028
tramp_1008:
	b	torture_common
	addiu	$at, $zero, 4032
tramp_1009:
	b	torture_common
	addiu	$at, $zero, 4036
tramp_1010:
	b	torture_common
	addiu	$at, $zero, 4040
tramp_1011:
	b	torture_common
	addiu	$at, $zero, 4044
tramp_1012:
	b	torture_common
	addiu	$at, $zero, 4048
tramp_1013:
	b	torture_common
	addiu	$at, $zero, 4052
tramp_1014:
	b	torture_common
	addiu	$at, $zero, 4056
tramp_1015:
	b	torture_common
	addiu	$at, $zero, 4060
tramp_1016:
	b	torture_common
	addiu	$at, $zero, 4064
tramp_1017:
	b	torture_common
	addiu	$at, $zero, 4068
tramp_1018:
	b	torture_common
	addiu	$at, $zero, 4072
tramp_1019:
	b	torture_common
	addiu	$at, $zero, 4076
tramp_1020:
	b	torture_common
	addiu	$at, $zero, 4080
tramp_1021:
	b	torture_common
	addiu	$at, $zero, 4084
tramp_1022:
	b	torture_common
	addiu	$at, $zero, 4088
tramp_1023:
	b	torture_common
	addiu	$at, $zero, 4092
__wrap_fx_computeScreenPointers:
	addiu	$sp, $sp, -32
	sw	$ra, 28($sp)
	lui	$t0, 0xdead
	ori	$t0, $t0, 0x0030
	lui	$t1, 0xdeae
	ori	$t1, $t1, 0x0031
	lui	$t2, 0xdeaf
	ori	$t2, $t2, 0x0032
	lui	$t3, 0xdeb0
	ori	$t3, $t3, 0x0033
	lui	$t4, 0xdeb1
	ori	$t4, $t4, 0x0034
	lui	$t5, 0xdeb2
	ori	$t5, $t5, 0x0035
	lui	$t6, 0xdeb3
	ori	$t6, $t6, 0x0036
	lui	$t7, 0xdeb4
	ori	$t7, $t7, 0x0037
	lui	$t8, 0xdeb5
	ori	$t8, $t8, 0x0038
	lui	$t9, 0xdeb6
	ori	$t9, $t9, 0x0039
	lui	$v0, 0xdeb7
	ori	$v0, $v0, 0x003a
	lui	$v1, 0xdeb8
	ori	$v1, $v1, 0x003b
	lui	$a0, 0xdeb9
	ori	$a0, $a0, 0x003c
	lui	$a1, 0xdeba
	ori	$a1, $a1, 0x003d
	lui	$a2, 0xdebb
	ori	$a2, $a2, 0x003e
	lui	$a3, 0xdebc
	ori	$a3, $a3, 0x003f
	lui	$gp, 0x5a5a
	lui	$at, 0xa5a5
	lui	$t9, %hi(__real_fx_computeScreenPointers)
	addiu	$t9, $t9, %lo(__real_fx_computeScreenPointers)
	jalr	$t9
	nop
	lui	$t0, 0xdead
	ori	$t0, $t0, 0x0040
	lui	$t1, 0xdeae
	ori	$t1, $t1, 0x0041
	lui	$t2, 0xdeaf
	ori	$t2, $t2, 0x0042
	lui	$t3, 0xdeb0
	ori	$t3, $t3, 0x0043
	lui	$t4, 0xdeb1
	ori	$t4, $t4, 0x0044
	lui	$t5, 0xdeb2
	ori	$t5, $t5, 0x0045
	lui	$t6, 0xdeb3
	ori	$t6, $t6, 0x0046
	lui	$t7, 0xdeb4
	ori	$t7, $t7, 0x0047
	lui	$t8, 0xdeb5
	ori	$t8, $t8, 0x0048
	lui	$t9, 0xdeb6
	ori	$t9, $t9, 0x0049
	lui	$v0, 0xdeb7
	ori	$v0, $v0, 0x004a
	lui	$v1, 0xdeb8
	ori	$v1, $v1, 0x004b
	lui	$a0, 0xdeb9
	ori	$a0, $a0, 0x004c
	lui	$a1, 0xdeba
	ori	$a1, $a1, 0x004d
	lui	$a2, 0xdebb
	ori	$a2, $a2, 0x004e
	lui	$a3, 0xdebc
	ori	$a3, $a3, 0x004f
	lui	$gp, 0x5a5a
	lui	$at, 0xa5a5
	lw	$ra, 28($sp)
	jr	$ra
	addiu	$sp, $sp, 32
	.data
	.align	2
torture_orig:
	.space	4096
torture_tramp:
	.word	tramp_0
	.word	tramp_1
	.word	tramp_2
	.word	tramp_3
	.word	tramp_4
	.word	tramp_5
	.word	tramp_6
	.word	tramp_7
	.word	tramp_8
	.word	tramp_9
	.word	tramp_10
	.word	tramp_11
	.word	tramp_12
	.word	tramp_13
	.word	tramp_14
	.word	tramp_15
	.word	tramp_16
	.word	tramp_17
	.word	tramp_18
	.word	tramp_19
	.word	tramp_20
	.word	tramp_21
	.word	tramp_22
	.word	tramp_23
	.word	tramp_24
	.word	tramp_25
	.word	tramp_26
	.word	tramp_27
	.word	tramp_28
	.word	tramp_29
	.word	tramp_30
	.word	tramp_31
	.word	tramp_32
	.word	tramp_33
	.word	tramp_34
	.word	tramp_35
	.word	tramp_36
	.word	tramp_37
	.word	tramp_38
	.word	tramp_39
	.word	tramp_40
	.word	tramp_41
	.word	tramp_42
	.word	tramp_43
	.word	tramp_44
	.word	tramp_45
	.word	tramp_46
	.word	tramp_47
	.word	tramp_48
	.word	tramp_49
	.word	tramp_50
	.word	tramp_51
	.word	tramp_52
	.word	tramp_53
	.word	tramp_54
	.word	tramp_55
	.word	tramp_56
	.word	tramp_57
	.word	tramp_58
	.word	tramp_59
	.word	tramp_60
	.word	tramp_61
	.word	tramp_62
	.word	tramp_63
	.word	tramp_64
	.word	tramp_65
	.word	tramp_66
	.word	tramp_67
	.word	tramp_68
	.word	tramp_69
	.word	tramp_70
	.word	tramp_71
	.word	tramp_72
	.word	tramp_73
	.word	tramp_74
	.word	tramp_75
	.word	tramp_76
	.word	tramp_77
	.word	tramp_78
	.word	tramp_79
	.word	tramp_80
	.word	tramp_81
	.word	tramp_82
	.word	tramp_83
	.word	tramp_84
	.word	tramp_85
	.word	tramp_86
	.word	tramp_87
	.word	tramp_88
	.word	tramp_89
	.word	tramp_90
	.word	tramp_91
	.word	tramp_92
	.word	tramp_93
	.word	tramp_94
	.word	tramp_95
	.word	tramp_96
	.word	tramp_97
	.word	tramp_98
	.word	tramp_99
	.word	tramp_100
	.word	tramp_101
	.word	tramp_102
	.word	tramp_103
	.word	tramp_104
	.word	tramp_105
	.word	tramp_106
	.word	tramp_107
	.word	tramp_108
	.word	tramp_109
	.word	tramp_110
	.word	tramp_111
	.word	tramp_112
	.word	tramp_113
	.word	tramp_114
	.word	tramp_115
	.word	tramp_116
	.word	tramp_117
	.word	tramp_118
	.word	tramp_119
	.word	tramp_120
	.word	tramp_121
	.word	tramp_122
	.word	tramp_123
	.word	tramp_124
	.word	tramp_125
	.word	tramp_126
	.word	tramp_127
	.word	tramp_128
	.word	tramp_129
	.word	tramp_130
	.word	tramp_131
	.word	tramp_132
	.word	tramp_133
	.word	tramp_134
	.word	tramp_135
	.word	tramp_136
	.word	tramp_137
	.word	tramp_138
	.word	tramp_139
	.word	tramp_140
	.word	tramp_141
	.word	tramp_142
	.word	tramp_143
	.word	tramp_144
	.word	tramp_145
	.word	tramp_146
	.word	tramp_147
	.word	tramp_148
	.word	tramp_149
	.word	tramp_150
	.word	tramp_151
	.word	tramp_152
	.word	tramp_153
	.word	tramp_154
	.word	tramp_155
	.word	tramp_156
	.word	tramp_157
	.word	tramp_158
	.word	tramp_159
	.word	tramp_160
	.word	tramp_161
	.word	tramp_162
	.word	tramp_163
	.word	tramp_164
	.word	tramp_165
	.word	tramp_166
	.word	tramp_167
	.word	tramp_168
	.word	tramp_169
	.word	tramp_170
	.word	tramp_171
	.word	tramp_172
	.word	tramp_173
	.word	tramp_174
	.word	tramp_175
	.word	tramp_176
	.word	tramp_177
	.word	tramp_178
	.word	tramp_179
	.word	tramp_180
	.word	tramp_181
	.word	tramp_182
	.word	tramp_183
	.word	tramp_184
	.word	tramp_185
	.word	tramp_186
	.word	tramp_187
	.word	tramp_188
	.word	tramp_189
	.word	tramp_190
	.word	tramp_191
	.word	tramp_192
	.word	tramp_193
	.word	tramp_194
	.word	tramp_195
	.word	tramp_196
	.word	tramp_197
	.word	tramp_198
	.word	tramp_199
	.word	tramp_200
	.word	tramp_201
	.word	tramp_202
	.word	tramp_203
	.word	tramp_204
	.word	tramp_205
	.word	tramp_206
	.word	tramp_207
	.word	tramp_208
	.word	tramp_209
	.word	tramp_210
	.word	tramp_211
	.word	tramp_212
	.word	tramp_213
	.word	tramp_214
	.word	tramp_215
	.word	tramp_216
	.word	tramp_217
	.word	tramp_218
	.word	tramp_219
	.word	tramp_220
	.word	tramp_221
	.word	tramp_222
	.word	tramp_223
	.word	tramp_224
	.word	tramp_225
	.word	tramp_226
	.word	tramp_227
	.word	tramp_228
	.word	tramp_229
	.word	tramp_230
	.word	tramp_231
	.word	tramp_232
	.word	tramp_233
	.word	tramp_234
	.word	tramp_235
	.word	tramp_236
	.word	tramp_237
	.word	tramp_238
	.word	tramp_239
	.word	tramp_240
	.word	tramp_241
	.word	tramp_242
	.word	tramp_243
	.word	tramp_244
	.word	tramp_245
	.word	tramp_246
	.word	tramp_247
	.word	tramp_248
	.word	tramp_249
	.word	tramp_250
	.word	tramp_251
	.word	tramp_252
	.word	tramp_253
	.word	tramp_254
	.word	tramp_255
	.word	tramp_256
	.word	tramp_257
	.word	tramp_258
	.word	tramp_259
	.word	tramp_260
	.word	tramp_261
	.word	tramp_262
	.word	tramp_263
	.word	tramp_264
	.word	tramp_265
	.word	tramp_266
	.word	tramp_267
	.word	tramp_268
	.word	tramp_269
	.word	tramp_270
	.word	tramp_271
	.word	tramp_272
	.word	tramp_273
	.word	tramp_274
	.word	tramp_275
	.word	tramp_276
	.word	tramp_277
	.word	tramp_278
	.word	tramp_279
	.word	tramp_280
	.word	tramp_281
	.word	tramp_282
	.word	tramp_283
	.word	tramp_284
	.word	tramp_285
	.word	tramp_286
	.word	tramp_287
	.word	tramp_288
	.word	tramp_289
	.word	tramp_290
	.word	tramp_291
	.word	tramp_292
	.word	tramp_293
	.word	tramp_294
	.word	tramp_295
	.word	tramp_296
	.word	tramp_297
	.word	tramp_298
	.word	tramp_299
	.word	tramp_300
	.word	tramp_301
	.word	tramp_302
	.word	tramp_303
	.word	tramp_304
	.word	tramp_305
	.word	tramp_306
	.word	tramp_307
	.word	tramp_308
	.word	tramp_309
	.word	tramp_310
	.word	tramp_311
	.word	tramp_312
	.word	tramp_313
	.word	tramp_314
	.word	tramp_315
	.word	tramp_316
	.word	tramp_317
	.word	tramp_318
	.word	tramp_319
	.word	tramp_320
	.word	tramp_321
	.word	tramp_322
	.word	tramp_323
	.word	tramp_324
	.word	tramp_325
	.word	tramp_326
	.word	tramp_327
	.word	tramp_328
	.word	tramp_329
	.word	tramp_330
	.word	tramp_331
	.word	tramp_332
	.word	tramp_333
	.word	tramp_334
	.word	tramp_335
	.word	tramp_336
	.word	tramp_337
	.word	tramp_338
	.word	tramp_339
	.word	tramp_340
	.word	tramp_341
	.word	tramp_342
	.word	tramp_343
	.word	tramp_344
	.word	tramp_345
	.word	tramp_346
	.word	tramp_347
	.word	tramp_348
	.word	tramp_349
	.word	tramp_350
	.word	tramp_351
	.word	tramp_352
	.word	tramp_353
	.word	tramp_354
	.word	tramp_355
	.word	tramp_356
	.word	tramp_357
	.word	tramp_358
	.word	tramp_359
	.word	tramp_360
	.word	tramp_361
	.word	tramp_362
	.word	tramp_363
	.word	tramp_364
	.word	tramp_365
	.word	tramp_366
	.word	tramp_367
	.word	tramp_368
	.word	tramp_369
	.word	tramp_370
	.word	tramp_371
	.word	tramp_372
	.word	tramp_373
	.word	tramp_374
	.word	tramp_375
	.word	tramp_376
	.word	tramp_377
	.word	tramp_378
	.word	tramp_379
	.word	tramp_380
	.word	tramp_381
	.word	tramp_382
	.word	tramp_383
	.word	tramp_384
	.word	tramp_385
	.word	tramp_386
	.word	tramp_387
	.word	tramp_388
	.word	tramp_389
	.word	tramp_390
	.word	tramp_391
	.word	tramp_392
	.word	tramp_393
	.word	tramp_394
	.word	tramp_395
	.word	tramp_396
	.word	tramp_397
	.word	tramp_398
	.word	tramp_399
	.word	tramp_400
	.word	tramp_401
	.word	tramp_402
	.word	tramp_403
	.word	tramp_404
	.word	tramp_405
	.word	tramp_406
	.word	tramp_407
	.word	tramp_408
	.word	tramp_409
	.word	tramp_410
	.word	tramp_411
	.word	tramp_412
	.word	tramp_413
	.word	tramp_414
	.word	tramp_415
	.word	tramp_416
	.word	tramp_417
	.word	tramp_418
	.word	tramp_419
	.word	tramp_420
	.word	tramp_421
	.word	tramp_422
	.word	tramp_423
	.word	tramp_424
	.word	tramp_425
	.word	tramp_426
	.word	tramp_427
	.word	tramp_428
	.word	tramp_429
	.word	tramp_430
	.word	tramp_431
	.word	tramp_432
	.word	tramp_433
	.word	tramp_434
	.word	tramp_435
	.word	tramp_436
	.word	tramp_437
	.word	tramp_438
	.word	tramp_439
	.word	tramp_440
	.word	tramp_441
	.word	tramp_442
	.word	tramp_443
	.word	tramp_444
	.word	tramp_445
	.word	tramp_446
	.word	tramp_447
	.word	tramp_448
	.word	tramp_449
	.word	tramp_450
	.word	tramp_451
	.word	tramp_452
	.word	tramp_453
	.word	tramp_454
	.word	tramp_455
	.word	tramp_456
	.word	tramp_457
	.word	tramp_458
	.word	tramp_459
	.word	tramp_460
	.word	tramp_461
	.word	tramp_462
	.word	tramp_463
	.word	tramp_464
	.word	tramp_465
	.word	tramp_466
	.word	tramp_467
	.word	tramp_468
	.word	tramp_469
	.word	tramp_470
	.word	tramp_471
	.word	tramp_472
	.word	tramp_473
	.word	tramp_474
	.word	tramp_475
	.word	tramp_476
	.word	tramp_477
	.word	tramp_478
	.word	tramp_479
	.word	tramp_480
	.word	tramp_481
	.word	tramp_482
	.word	tramp_483
	.word	tramp_484
	.word	tramp_485
	.word	tramp_486
	.word	tramp_487
	.word	tramp_488
	.word	tramp_489
	.word	tramp_490
	.word	tramp_491
	.word	tramp_492
	.word	tramp_493
	.word	tramp_494
	.word	tramp_495
	.word	tramp_496
	.word	tramp_497
	.word	tramp_498
	.word	tramp_499
	.word	tramp_500
	.word	tramp_501
	.word	tramp_502
	.word	tramp_503
	.word	tramp_504
	.word	tramp_505
	.word	tramp_506
	.word	tramp_507
	.word	tramp_508
	.word	tramp_509
	.word	tramp_510
	.word	tramp_511
	.word	tramp_512
	.word	tramp_513
	.word	tramp_514
	.word	tramp_515
	.word	tramp_516
	.word	tramp_517
	.word	tramp_518
	.word	tramp_519
	.word	tramp_520
	.word	tramp_521
	.word	tramp_522
	.word	tramp_523
	.word	tramp_524
	.word	tramp_525
	.word	tramp_526
	.word	tramp_527
	.word	tramp_528
	.word	tramp_529
	.word	tramp_530
	.word	tramp_531
	.word	tramp_532
	.word	tramp_533
	.word	tramp_534
	.word	tramp_535
	.word	tramp_536
	.word	tramp_537
	.word	tramp_538
	.word	tramp_539
	.word	tramp_540
	.word	tramp_541
	.word	tramp_542
	.word	tramp_543
	.word	tramp_544
	.word	tramp_545
	.word	tramp_546
	.word	tramp_547
	.word	tramp_548
	.word	tramp_549
	.word	tramp_550
	.word	tramp_551
	.word	tramp_552
	.word	tramp_553
	.word	tramp_554
	.word	tramp_555
	.word	tramp_556
	.word	tramp_557
	.word	tramp_558
	.word	tramp_559
	.word	tramp_560
	.word	tramp_561
	.word	tramp_562
	.word	tramp_563
	.word	tramp_564
	.word	tramp_565
	.word	tramp_566
	.word	tramp_567
	.word	tramp_568
	.word	tramp_569
	.word	tramp_570
	.word	tramp_571
	.word	tramp_572
	.word	tramp_573
	.word	tramp_574
	.word	tramp_575
	.word	tramp_576
	.word	tramp_577
	.word	tramp_578
	.word	tramp_579
	.word	tramp_580
	.word	tramp_581
	.word	tramp_582
	.word	tramp_583
	.word	tramp_584
	.word	tramp_585
	.word	tramp_586
	.word	tramp_587
	.word	tramp_588
	.word	tramp_589
	.word	tramp_590
	.word	tramp_591
	.word	tramp_592
	.word	tramp_593
	.word	tramp_594
	.word	tramp_595
	.word	tramp_596
	.word	tramp_597
	.word	tramp_598
	.word	tramp_599
	.word	tramp_600
	.word	tramp_601
	.word	tramp_602
	.word	tramp_603
	.word	tramp_604
	.word	tramp_605
	.word	tramp_606
	.word	tramp_607
	.word	tramp_608
	.word	tramp_609
	.word	tramp_610
	.word	tramp_611
	.word	tramp_612
	.word	tramp_613
	.word	tramp_614
	.word	tramp_615
	.word	tramp_616
	.word	tramp_617
	.word	tramp_618
	.word	tramp_619
	.word	tramp_620
	.word	tramp_621
	.word	tramp_622
	.word	tramp_623
	.word	tramp_624
	.word	tramp_625
	.word	tramp_626
	.word	tramp_627
	.word	tramp_628
	.word	tramp_629
	.word	tramp_630
	.word	tramp_631
	.word	tramp_632
	.word	tramp_633
	.word	tramp_634
	.word	tramp_635
	.word	tramp_636
	.word	tramp_637
	.word	tramp_638
	.word	tramp_639
	.word	tramp_640
	.word	tramp_641
	.word	tramp_642
	.word	tramp_643
	.word	tramp_644
	.word	tramp_645
	.word	tramp_646
	.word	tramp_647
	.word	tramp_648
	.word	tramp_649
	.word	tramp_650
	.word	tramp_651
	.word	tramp_652
	.word	tramp_653
	.word	tramp_654
	.word	tramp_655
	.word	tramp_656
	.word	tramp_657
	.word	tramp_658
	.word	tramp_659
	.word	tramp_660
	.word	tramp_661
	.word	tramp_662
	.word	tramp_663
	.word	tramp_664
	.word	tramp_665
	.word	tramp_666
	.word	tramp_667
	.word	tramp_668
	.word	tramp_669
	.word	tramp_670
	.word	tramp_671
	.word	tramp_672
	.word	tramp_673
	.word	tramp_674
	.word	tramp_675
	.word	tramp_676
	.word	tramp_677
	.word	tramp_678
	.word	tramp_679
	.word	tramp_680
	.word	tramp_681
	.word	tramp_682
	.word	tramp_683
	.word	tramp_684
	.word	tramp_685
	.word	tramp_686
	.word	tramp_687
	.word	tramp_688
	.word	tramp_689
	.word	tramp_690
	.word	tramp_691
	.word	tramp_692
	.word	tramp_693
	.word	tramp_694
	.word	tramp_695
	.word	tramp_696
	.word	tramp_697
	.word	tramp_698
	.word	tramp_699
	.word	tramp_700
	.word	tramp_701
	.word	tramp_702
	.word	tramp_703
	.word	tramp_704
	.word	tramp_705
	.word	tramp_706
	.word	tramp_707
	.word	tramp_708
	.word	tramp_709
	.word	tramp_710
	.word	tramp_711
	.word	tramp_712
	.word	tramp_713
	.word	tramp_714
	.word	tramp_715
	.word	tramp_716
	.word	tramp_717
	.word	tramp_718
	.word	tramp_719
	.word	tramp_720
	.word	tramp_721
	.word	tramp_722
	.word	tramp_723
	.word	tramp_724
	.word	tramp_725
	.word	tramp_726
	.word	tramp_727
	.word	tramp_728
	.word	tramp_729
	.word	tramp_730
	.word	tramp_731
	.word	tramp_732
	.word	tramp_733
	.word	tramp_734
	.word	tramp_735
	.word	tramp_736
	.word	tramp_737
	.word	tramp_738
	.word	tramp_739
	.word	tramp_740
	.word	tramp_741
	.word	tramp_742
	.word	tramp_743
	.word	tramp_744
	.word	tramp_745
	.word	tramp_746
	.word	tramp_747
	.word	tramp_748
	.word	tramp_749
	.word	tramp_750
	.word	tramp_751
	.word	tramp_752
	.word	tramp_753
	.word	tramp_754
	.word	tramp_755
	.word	tramp_756
	.word	tramp_757
	.word	tramp_758
	.word	tramp_759
	.word	tramp_760
	.word	tramp_761
	.word	tramp_762
	.word	tramp_763
	.word	tramp_764
	.word	tramp_765
	.word	tramp_766
	.word	tramp_767
	.word	tramp_768
	.word	tramp_769
	.word	tramp_770
	.word	tramp_771
	.word	tramp_772
	.word	tramp_773
	.word	tramp_774
	.word	tramp_775
	.word	tramp_776
	.word	tramp_777
	.word	tramp_778
	.word	tramp_779
	.word	tramp_780
	.word	tramp_781
	.word	tramp_782
	.word	tramp_783
	.word	tramp_784
	.word	tramp_785
	.word	tramp_786
	.word	tramp_787
	.word	tramp_788
	.word	tramp_789
	.word	tramp_790
	.word	tramp_791
	.word	tramp_792
	.word	tramp_793
	.word	tramp_794
	.word	tramp_795
	.word	tramp_796
	.word	tramp_797
	.word	tramp_798
	.word	tramp_799
	.word	tramp_800
	.word	tramp_801
	.word	tramp_802
	.word	tramp_803
	.word	tramp_804
	.word	tramp_805
	.word	tramp_806
	.word	tramp_807
	.word	tramp_808
	.word	tramp_809
	.word	tramp_810
	.word	tramp_811
	.word	tramp_812
	.word	tramp_813
	.word	tramp_814
	.word	tramp_815
	.word	tramp_816
	.word	tramp_817
	.word	tramp_818
	.word	tramp_819
	.word	tramp_820
	.word	tramp_821
	.word	tramp_822
	.word	tramp_823
	.word	tramp_824
	.word	tramp_825
	.word	tramp_826
	.word	tramp_827
	.word	tramp_828
	.word	tramp_829
	.word	tramp_830
	.word	tramp_831
	.word	tramp_832
	.word	tramp_833
	.word	tramp_834
	.word	tramp_835
	.word	tramp_836
	.word	tramp_837
	.word	tramp_838
	.word	tramp_839
	.word	tramp_840
	.word	tramp_841
	.word	tramp_842
	.word	tramp_843
	.word	tramp_844
	.word	tramp_845
	.word	tramp_846
	.word	tramp_847
	.word	tramp_848
	.word	tramp_849
	.word	tramp_850
	.word	tramp_851
	.word	tramp_852
	.word	tramp_853
	.word	tramp_854
	.word	tramp_855
	.word	tramp_856
	.word	tramp_857
	.word	tramp_858
	.word	tramp_859
	.word	tramp_860
	.word	tramp_861
	.word	tramp_862
	.word	tramp_863
	.word	tramp_864
	.word	tramp_865
	.word	tramp_866
	.word	tramp_867
	.word	tramp_868
	.word	tramp_869
	.word	tramp_870
	.word	tramp_871
	.word	tramp_872
	.word	tramp_873
	.word	tramp_874
	.word	tramp_875
	.word	tramp_876
	.word	tramp_877
	.word	tramp_878
	.word	tramp_879
	.word	tramp_880
	.word	tramp_881
	.word	tramp_882
	.word	tramp_883
	.word	tramp_884
	.word	tramp_885
	.word	tramp_886
	.word	tramp_887
	.word	tramp_888
	.word	tramp_889
	.word	tramp_890
	.word	tramp_891
	.word	tramp_892
	.word	tramp_893
	.word	tramp_894
	.word	tramp_895
	.word	tramp_896
	.word	tramp_897
	.word	tramp_898
	.word	tramp_899
	.word	tramp_900
	.word	tramp_901
	.word	tramp_902
	.word	tramp_903
	.word	tramp_904
	.word	tramp_905
	.word	tramp_906
	.word	tramp_907
	.word	tramp_908
	.word	tramp_909
	.word	tramp_910
	.word	tramp_911
	.word	tramp_912
	.word	tramp_913
	.word	tramp_914
	.word	tramp_915
	.word	tramp_916
	.word	tramp_917
	.word	tramp_918
	.word	tramp_919
	.word	tramp_920
	.word	tramp_921
	.word	tramp_922
	.word	tramp_923
	.word	tramp_924
	.word	tramp_925
	.word	tramp_926
	.word	tramp_927
	.word	tramp_928
	.word	tramp_929
	.word	tramp_930
	.word	tramp_931
	.word	tramp_932
	.word	tramp_933
	.word	tramp_934
	.word	tramp_935
	.word	tramp_936
	.word	tramp_937
	.word	tramp_938
	.word	tramp_939
	.word	tramp_940
	.word	tramp_941
	.word	tramp_942
	.word	tramp_943
	.word	tramp_944
	.word	tramp_945
	.word	tramp_946
	.word	tramp_947
	.word	tramp_948
	.word	tramp_949
	.word	tramp_950
	.word	tramp_951
	.word	tramp_952
	.word	tramp_953
	.word	tramp_954
	.word	tramp_955
	.word	tramp_956
	.word	tramp_957
	.word	tramp_958
	.word	tramp_959
	.word	tramp_960
	.word	tramp_961
	.word	tramp_962
	.word	tramp_963
	.word	tramp_964
	.word	tramp_965
	.word	tramp_966
	.word	tramp_967
	.word	tramp_968
	.word	tramp_969
	.word	tramp_970
	.word	tramp_971
	.word	tramp_972
	.word	tramp_973
	.word	tramp_974
	.word	tramp_975
	.word	tramp_976
	.word	tramp_977
	.word	tramp_978
	.word	tramp_979
	.word	tramp_980
	.word	tramp_981
	.word	tramp_982
	.word	tramp_983
	.word	tramp_984
	.word	tramp_985
	.word	tramp_986
	.word	tramp_987
	.word	tramp_988
	.word	tramp_989
	.word	tramp_990
	.word	tramp_991
	.word	tramp_992
	.word	tramp_993
	.word	tramp_994
	.word	tramp_995
	.word	tramp_996
	.word	tramp_997
	.word	tramp_998
	.word	tramp_999
	.word	tramp_1000
	.word	tramp_1001
	.word	tramp_1002
	.word	tramp_1003
	.word	tramp_1004
	.word	tramp_1005
	.word	tramp_1006
	.word	tramp_1007
	.word	tramp_1008
	.word	tramp_1009
	.word	tramp_1010
	.word	tramp_1011
	.word	tramp_1012
	.word	tramp_1013
	.word	tramp_1014
	.word	tramp_1015
	.word	tramp_1016
	.word	tramp_1017
	.word	tramp_1018
	.word	tramp_1019
	.word	tramp_1020
	.word	tramp_1021
	.word	tramp_1022
	.word	tramp_1023
