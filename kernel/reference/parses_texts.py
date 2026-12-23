# Made-up NB texts that go to the corners of NEos's parser, for parses.c: SEED COUNT FOLDER writes COUNT files into FOLDER.
import random, sys
r = random.Random(int(sys.argv[1])); count = int(sys.argv[2])
names = ['a','b','x','y_1','foo','bar','G','N','MAX','s','msg','msg_len','p0','tmp','f','g','main','init','a.b','x:','é','if','push','7up','-n','0x','i32']
types = ['i32','i64','f32','f64','void','u8','', 'str','buf','out','ptr','averyveryverylongtypename','x']
nums = ['0','1','-1','+5','42','0x10','0X1f','-0x80000000','0xFFFFFFFF','4294967296','-2147483649','99999999999999999999','-99999999999999999999',
        '0x7fffffffffffffff','0x8000000000000000','017','08','0b1','1e3','1.5','-0.0','.5','5.','1e','e1','1e+','0x1p3','0x.8p1','1e40','1e-46','3.4028235e38',
        '1.17549435e-38','7.0064923216240854e-46','1.4012984643e-45','16777217','0.1','--1','+','-','1_0','0x','0xg','1f','١','12abc','0x1.fffffep127','nan','inf','-inf','1.0e0010','00012','+0x10','- 1']
ops = ['nop','push','pushf','get','set','tee','drop','dup','global_get','global_set','add','sub','mul','div','mod','div_u','mod_u','rem_u','eq','ne','lt','gt','le','ge','eqz',
 'lt_u','gt_u','le_u','ge_u','and','or','xor','shl','shr','shr_u','load','store','load8','store8','load16','store16','if','else','end','block','loop','branch','jump','call',
 'return','select','fadd','fsub','fmul','fdiv','fneg','i2f','f2i','fload','fstore','fabs','feq','fne','flt','fgt','fle','fge','fsqrt','fmin','fmax','mem_size','mem_grow',
 'bogus','PUSH','load32','rem','']
ws = [' ',' ',' ','  ','\t','\x0b','\x0c','\r',' \t ']
def w(): return r.choice(ws)
def name(): return r.choice(names) if r.random()<0.9 else ''.join(r.choice('abcxyz_019.:-"(),') for _ in range(r.randint(1,r.choice([3,8,70,140]))))
def num(): return r.choice(nums) if r.random()<0.8 else str(r.randint(-2**33,2**33))
def operand(): return r.choice([num, name, lambda:''])()
def ins():
    k = r.random()
    if k<0.7: return r.choice(ops)+w()+operand()
    if k<0.8: return r.choice(ops)
    return r.choice(ops)+w()+operand()+w()+operand()
def line():
    k = r.random()
    if k<0.06: return '// '+r.choice(['memory','init','format','decoder','name','category','memory ','Memory','x'])+r.choice([':',': ',' : ',':  ',''])+r.choice([num(),name(),'nb','kernel','', '-3','70000','3 4','0x10'])
    if k<0.12:
        ps = r.choice([', ',',',' ',' , ']).join(r.choice(types) for _ in range(r.choice([0,1,2,3,5,31,32,33,40])))
        return r.choice(['// extern ','//extern ','//  extern ','// extern','// extern  ','/// extern '])+r.choice(types)+r.choice([' ','  ',''])+name()+r.choice(['(','( ',' (',''])+ps+r.choice([')','',') // x',');'])
    if k<0.17: return r.choice(['string','string ',' string','\tstring','String','strings'])+w()+name()+r.choice([' ','','  ','\t'])+r.choice(['"','',"'"])+''.join(r.choice('abc de\\"\t/é%') for _ in range(r.choice([0,1,5,40])))+r.choice(['"','','" x','""'])
    if k<0.24: return 'const'+w()+name()+w()+operand()+r.choice(['',' extra'])
    if k<0.30: return 'global'+w()+name()+w()+r.choice(['',r.choice(types)+w()])+operand()
    if k<0.33: return r.choice(['struct','field'])+w()+r.choice([name(),''])+w()+r.choice(types)
    if k<0.42: return r.choice(['func','export func','export','export  func','func export','export funky'])+w()+r.choice([name(),name(),''])+r.choice(['',' -> '+r.choice(types),' ->',' -> ',' - > i32',' i32 ->'])
    if k<0.52: return r.choice(['param','local'])+w()+r.choice([name(),name(),''])+w()+r.choice(types)
    if k<0.56: return ins()+' // '+r.choice(['memory: 9','extern i32 zz(i32)','x'])
    if k<0.58: return w().join(ins() for _ in range(r.choice([20,31,32,33,64,70])))
    if k<0.60: return ''
    if k<0.61: return '\x00'+ins()
    if k<0.62: return ''.join(chr(r.randint(1,255)) for _ in range(r.randint(1,30)))
    return w().join(ins() for _ in range(r.randint(1,4)))
for i in range(count):
    n = r.choice([1,3,10,30,100])
    t = r.choice(['\n','\n','\n','\r\n']).join((w() if r.random()<0.3 else '')+line()+(w() if r.random()<0.2 else '') for _ in range(n))+r.choice(['\n',''])
    open(sys.argv[3]+'/s%05d.nb'%i,'w',encoding='utf-8',errors='replace',newline='').write(t)
