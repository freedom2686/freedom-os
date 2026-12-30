/* Рушій JavaScript: мова, бібліотека, збирач сміття, зіпсовані програми. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../js.h"
#include "../dom.h"

void *kmalloc(uint32_t n) { return malloc(n); }
void kfree(void *p) { free(p); }

static int steps, verbose;
static uint32_t clock_ms;
static char logbuf[65536];
static int stop(void *u) { (void)u; return ++steps > 3000; }
static void log_(void *u, int l, const char *s) { (void)u; (void)l; if (strlen(logbuf) + strlen(s) + 2 < sizeof logbuf) { strcat(logbuf, s); strcat(logbuf, "\n"); } if (verbose) printf("  log: %s\n", s); }
static uint32_t ms(void *u) { (void)u; return clock_ms += 1; }
static uint32_t now(void *u) { (void)u; return 1767225600; }                /* 2026-01-01 */
static int cmd(void *u, const char *n, const char *a, struct node *e, int *o) { (void)u; (void)n; (void)a; (void)e; (void)o; return 0; }
static const char *info(void *u, const char *n) { (void)u; return !strcmp(n, "state") ? "complete" : "http://test.local/dir/page.html?q=1#h"; }

static trap_t trap;
static struct doc d;
static struct js *start(const char *html, size_t limit) {
    static const struct js_host h = { 0, stop, log_, ms, now, cmd, info };

    if (setjmp(trap)) { printf("FAIL: doc out of memory\n"); exit(1); }
    dom_init(&d, 64u << 20, &trap);
    dom_parse(&d, html, (uint32_t)strlen(html));
    steps = 0; logbuf[0] = 0;
    struct js *j = js_new(&d, &h, limit, (uintptr_t)__builtin_frame_address(0) - 3u * 1024 * 1024);
    if (!j || logbuf[0]) { printf("FAIL: js_new: %s\n", logbuf); exit(1); }
    return j;
}
static void finish(struct js *j) { js_free(j); dom_destroy(&d); }

struct t { const char *src, *want; };
static const struct t T[] = {
    /* вирази */
    { "1+2*3", "7" }, { "0.1+0.2", "0.30000000000000004" }, { "1/3", "0.3333333333333333" }, { "5e-324", "5e-324" }, { "1.7976931348623157e308", "1.7976931348623157e+308" }, { "123456789012345680000", "123456789012345680000" },
    { "1e21", "1e+21" }, { "0.000001", "0.000001" }, { "1e-7", "1e-7" }, { "100", "100" }, { "-0", "0" }, { "1/-0", "-Infinity" }, { "0.5", "0.5" }, { "1.005*1000", "1004.9999999999999" }, { "4.35*100", "434.99999999999994" },
    { "'5'*'2'", "10" }, { "'a'+1+2", "a12" }, { "1+2+'a'", "3a" }, { "7%3+'|'+(-7%3)+'|'+5.5%2", "1|-1|1.5" }, { "2**10+2**-1", "1024.5" }, { "2**3**2", "512" }, { "~5+'|'+(5&3)+'|'+(5|3)+'|'+(5^3)", "-6|1|7|6" }, { "1<<31", "-2147483648" }, { "-1>>>0", "4294967295" }, { "2147483648|0", "-2147483648" },
    { "[1,2]==='1,2'", "false" }, { "[1,2]=='1,2'", "true" }, { "null==undefined", "true" }, { "null==0", "false" }, { "NaN===NaN", "false" }, { "'b'>'a'", "true" }, { "'10'<'9'", "true" }, { "10<'9'", "false" },
    { "typeof null+typeof undefined+typeof {}+typeof (()=>1)+typeof 1+typeof ''+typeof Symbol()+typeof nope", "objectundefinedobjectfunctionnumberstringsymbolundefined" }, { "void 0", "undefined" }, { "(1,2,3)", "3" },
    { "let a=5; a++ + ++a", "12" }, { "let o={a:1}; o.a+=5; o['b']=2; o.a*o.b", "12" }, { "let q; q?\?=3; q||=9; q&&=4; q", "4" }, { "true?1:2", "1" }, { "null?\?'x'", "x" }, { "({a:{b:1}}).a?.b", "1" }, { "let z=null; z?.a.b.c", "undefined" }, { "let z2={}; z2.f?.(1)", "undefined" }, { "0x1F+0b11+0o7+1_000", "1041" },
    { "`a${1+1}b${'c'}`", "a2bc" }, { "`x${`y${1}`}z`", "xy1z" }, { "'\\u0416\\x41\\n'.length", "3" }, { "'\\u{1F600}'.length", "1" }, { "[,1,,2].length", "4" }, { "[...'абв'].reverse().join('')", "вба" }, { "(o=>{const a=Array.prototype,r=a.reverse.call(o)===o;a.sort.call(o);a.unshift.call(o,0);const s=a.splice.call(o,1,1);return r+a.join.call(o)+'|'+s+'|'+a.pop.call(o)+a.shift.call(o)+o.length+(3 in o)})({0:2,1:1,2:3,length:3})", "true0,2,3|1|301false" }, { "'Привіт'.toUpperCase()+'ЇЖАК'.toLowerCase()", "ПРИВІТїжак" },
    /* керування */
    { "let s=0; for(let i=0;i<10;i++){ if(i==3)continue; if(i==6)break; s+=i } s", "12" }, { "let r=[]; for(const k in {a:1,b:2}) r.push(k); r.join()", "a,b" }, { "let r2=0; for(const x of [1,2,3]) r2+=x; r2", "6" }, { "var i=0; do i++; while(i<5); i", "5" },
    { "let o1=''; outer: for(let i=0;i<3;i++) for(let j=0;j<3;j++){ if(j==1) continue outer; if(i==2) break outer; o1+=i+''+j+' ' } o1", "00 10 " }, { "function f(x){switch(x){case 1:return 'one';case 2:case 3:return 'few';default:return 'many'}} f(1)+f(3)+f(9)", "onefewmany" },
    { "function g(){try{throw new Error('x')}catch(e){return e.message}finally{globalThis.fin=1}} g()+fin", "x1" }, { "function h(){for(;;){try{return 1}finally{break}} return 2} h()", "2" }, { "try{null.x}catch(e){e.name+': '+e.message}", "TypeError: Cannot read properties of null (reading 'x')" }, { "try{nope}catch(e){''+e}", "ReferenceError: nope is not defined" },
    { "try{ let a1=a2; let a2=1 }catch(e){e.name}", "ReferenceError" }, { "try{const c=1; c=2}catch(e){e.name}", "TypeError" }, { "let fs=[]; for(let i=0;i<3;i++) fs.push(()=>i); fs.map(f=>f()).join()", "0,1,2" }, { "var fv=[]; for(var i=0;i<3;i++) fv.push(()=>i); fv.map(f=>f()).join()", "3,3,3" }, { "{ let x=1; { let x=2 } x }", "1" }, { "if(0){}else if(1){'y'}", "y" },
    /* функції */
    { "function fact(n){return n<2?1:n*fact(n-1)} fact(10)", "3628800" }, { "(function(){return arguments.length})(1,2,3)", "3" }, { "((a,b=a+1,...c)=>a+b+c.length)(1,undefined,5,6)", "5" }, { "const add=a=>b=>a+b; add(2)(3)", "5" }, { "hoisted(); function hoisted(){return 'ok'}", "ok" }, { "Math.max(...[1,5,3])", "5" },
    { "function T1(){this.v=1} T1.prototype.g=function(){return this.v}; new T1().g()", "1" }, { "(function(){return typeof this}).call(5)", "number" }, { "((x)=>x*2).bind(null,4)()", "8" }, { "[1,2,3].map(function(x){return x*this.k},{k:10}).join()", "10,20,30" }, { "function d1({a,b:{c=5}={}},[x,,y]=[1,2,3]){return a+c+x+y} d1({a:1})", "10" },
    { "let [p,q1=7,...rest]=[1,,3,4]; p+q1+rest.length", "10" }, { "let {a:aa,...others}={a:1,b:2,c:3}; Object.keys(others).join()", "b,c" }, { "let x9=1,y9=2; [x9,y9]=[y9,x9]; x9+','+y9", "2,1" }, { "(()=>{ return\n1 })()", "undefined" }, { "var fe=function me(n){return n?me(n-1):'end'}; fe(3)", "end" }, { "(function(a,b){}).length+(function nm(){}).name", "2nm" }, { "new Function('a','b','return a*b')(6,7)", "42" },
    { "(function(){ return (()=>arguments[0])() })(9)", "9" }, { "function c0(){ if(1){ function inner(){return 3} } return inner() } c0()", "3" }, { "String(function  foo ( a ) { return a })", "function  foo ( a ) { return a }" },
    /* об'єкти і класи */
    { "class A{constructor(x){this.x=x} get dbl(){return this.x*2} static make(){return new A(4)} m(){return 'A'}} class B extends A{constructor(){super(3);this.y=1} m(){return super.m()+'B'}} new B().dbl+new B().m()+A.make().x+(new B instanceof A)", "6AB4true" },
    { "class C1{#p=5; n=this.#p+1; static s=2; get p(){return this.#p} set p(v){this.#p=v}} let c1=new C1; c1.p=9; c1.p+c1.n+C1.s", "17" }, { "class D1 extends Array{sum(){return this.reduce((a,b)=>a+b,0)}} let d1=new D1; d1.push(1,2,3); d1.sum()+d1.length", "9" }, { "class E1 extends Error{constructor(m){super(m);this.name='E1'}} try{throw new E1('boo')}catch(e){e+''+(e instanceof Error)}", "E1: bootrue" },
    { "let g1={get a(){return this._a||'none'},set a(v){this._a=v+'!'}}; let b4=g1.a; g1.a='x'; b4+g1.a", "nonex!" }, { "let k='dyn'; ({[k+1]:5,m(){return 1},async am(){},*gm(){}}).dyn1", "5" }, { "JSON.stringify({b:1,a:[1,'x',null,undefined,()=>1],c:undefined,d:{e:true}})", "{\"b\":1,\"a\":[1,\"x\",null,null,null],\"d\":{\"e\":true}}" }, { "JSON.stringify([1,{a:2}],null,2)", "[\n  1,\n  {\n    \"a\": 2\n  }\n]" },
    { "JSON.parse('{\"a\":[1,2,{\"b\":\"\\\\u0416\\\\n\"}],\"c\":-1.5e2}').a[2].b", "Ж\n" }, { "try{JSON.parse('{bad')}catch(e){e.name}", "SyntaxError" }, { "try{let c={};c.c=c;JSON.stringify(c)}catch(e){e.name}", "TypeError" }, { "Object.entries({x:1,y:2}).map(([k,v])=>k+v).join()", "x1,y2" }, { "Object.assign({},{a:1},null,{b:2}).b", "2" }, { "Object.keys({b:1,2:1,a:1,1:1}).join()", "1,2,b,a" },
    { "'a' in {a:1}", "true" }, { "delete {a:1}.a", "true" }, { "let o5={a:1,b:2}; delete o5.a; Object.keys(o5).join()", "b" }, { "Object.freeze([1,2]).length", "2" }, { "let o6=Object.create({inh:1}); o6.inh+Object.keys(o6).length", "1" }, { "({}).toString()+[].toString.call(null===1)", "[object Object][object Boolean]" },
    { "let o7={}; for(let i=0;i<100;i++) o7['k'+i]=i; delete o7.k50; o7.k99+Object.keys(o7).length+(o7.k50===undefined)", "199" }, { "let o8={valueOf(){return 4},toString(){return 's'}}; o8*2+`${o8}`", "8s" }, { "[]+{}", "[object Object]" }, { "let cnt=0; let o9={a:cnt++,b:cnt++}; o9.a+o9.b", "1" },
    /* масиви і рядки */
    { "[3,1,10,2].sort().join()", "1,10,2,3" }, { "[3,1,10,2].sort((a,b)=>a-b).join()", "1,2,3,10" }, { "let s1=[]; for(let i=0;i<200;i++) s1.push({k:i%7,i}); s1.sort((a,b)=>a.k-b.k); let ok=true; for(let i=1;i<200;i++) if(s1[i].k<s1[i-1].k||(s1[i].k==s1[i-1].k&&s1[i].i<s1[i-1].i)) ok=false; ok", "true" },
    { "[1,2,3,4,5].splice(1,2).join()", "2,3" }, { "let a3=[1,2,5]; a3.splice(2,0,3,4); a3.join()", "1,2,3,4,5" }, { "[1,[2,[3,[4]]]].flat(Infinity).join()", "1,2,3,4" }, { "[1,2,3].includes(2)+''+[NaN].includes(NaN)+[NaN].indexOf(NaN)", "truetrue-1" }, { "Array.from({length:3},(_, i)=>i*i).join()", "0,1,4" }, { "[1,2,3,4].reduce((a,b)=>a+b)", "10" }, { "[5,1].concat([2],[[3]]).length", "4" }, { "Array(3).fill(0).join()", "0,0,0" }, { "let a5=[1,2,3]; a5.length=1; a5.push(9); a5.join()", "1,9" }, { "[..."
      "new Set([1,1,2])].join()", "1,2" }, { "[1,2,3].at(-1)", "3" }, { "[1,2,3,4].findLast(x=>x%2)", "3" },
    { "'a-b-c'.split('-').join('+')", "a+b+c" }, { "'abc'.split('').length", "3" }, { "' x '.trim()+'|'", "x|" }, { "'abc'.padStart(5,'*')+'5'.padEnd(3,'0')", "**abc500" }, { "'hello'.slice(-3,-1)+'hello'.substring(3,1)+'hello'.substr(1,2)", "llelel" }, { "'x'.repeat(3)", "xxx" }, { "'Слава Україні'.indexOf('Україні')", "6" }, { "'aXbX'.replace('X','$&$&')", "aXXbX" }, { "'aXbX'.replaceAll('X',()=>'-')", "a-b-" }, { "'abc'.charCodeAt(1)+'abc'[2]+'abc'.at(-1)", "98cc" }, { "'a,b;c'.split(/[,;]/).join('')", "abc" }, { "'%d'.concat(1,2)", "%d12" },
    { "let big=''; for(let i=0;i<20000;i++) big+='ab'; big.length+big.slice(-3)+big.charAt(20001)", "40000babb" }, { "'b'.localeCompare('a')+'a'.localeCompare('b')", "0" },
    /* регулярні вирази */
    { "/(\\d+)-(\\d+)/.exec('tel 12-34')[2]", "34" }, { "'2024-05-06'.replace(/(\\d+)-(\\d+)-(\\d+)/,'$3.$2.$1')", "06.05.2024" }, { "'aBc'.replace(/[A-Z]/g,m=>'_'+m.toLowerCase())", "a_bc" }, { "/^[\\w.]+@[\\w.]+\\.\\w+$/.test('a.b@c.de')", "true" }, { "'a1b22'.match(/\\d+/g).join()", "1,22" }, { "/(?<y>\\d{4})/.exec('in 1999').groups.y", "1999" }, { "/a.*?b/.exec('xaabab')[0]", "aab" }, { "/(a|ab)(c|bcd)(d*)/.exec('abcd').join('|')", "abcd|a|bcd|" }, { "/(?=.*\\d)(?=.*[a-z]).{4,}/.test('abc1')", "true" }, { "/(?<=\\$)\\d+/.exec('cost $42')[0]", "42" }, { "/(['\"]).*?\\1/.exec('say \"hi\"')[0]", "\"hi\"" }, { "/ПРИВІТ/i.test('привіт')", "true" },
    { "/^(?:a|b)+$/.test('abab'.repeat(50))", "true" }, { "'x'.match(/y/)", "null" }, { "[...'a1b2'.matchAll(/([a-z])(\\d)/g)].map(m=>m[2]+m[1]).join()", "1a,2b" }, { "'one  two'.split(/\\s+/).length", "2" }, { "/[^\\d\\s]+/.exec('12 ab')[0]", "ab" }, { "/\\bfoo\\b/.test('a foo b')", "true" }, { "let re=/a/g; re.test('aa'); re.lastIndex", "1" }, { "/x{2,3}/.exec('axxxx')[0]", "xxx" }, { "try{new RegExp('(')}catch(e){e.name}", "SyntaxError" }, { "/[\\u0400-\\u04FF]+/.exec('abc їжак')[0]", "їжак" }, { "/^\\/a\\/b$/.test('/a/b')+''+/[/]/.test('/')", "truetrue" },
    /* числа */
    { "(1.005).toFixed(2)+(2.5).toFixed(0)+(1234.5678).toFixed(1)+(0).toFixed(2)", "1.0031234.60.00" }, { "(255).toString(16)+(5).toString(2)+(0.5).toString(2)", "ff1010.1" }, { "parseInt('42px')+parseInt('0x1f')+parseInt('101',2)+parseFloat('3.14abc')", "81.14" }, { "isNaN(parseInt('x'))", "true" }, { "Number('')+Number(' 12 ')+Number('0x10')", "28" }, { "Number('1a')", "NaN" }, { "(123.456).toPrecision(4)+(0.00001).toPrecision(1)", "123.50.00001" }, { "(1234567.891).toLocaleString()", "1,234,567.891" }, { "Number.isInteger(5)+''+Number.isSafeInteger(2**53)", "truefalse" },
    { "Math.round(2.5)+Math.round(-2.5)+Math.floor(-1.5)+Math.ceil(1.2)+Math.trunc(-1.9)", "0" }, { "Math.abs(Math.sin(Math.PI/6)-0.5)<1e-15&&Math.abs(Math.cos(Math.PI/3)-0.5)<1e-15", "true" }, { "Math.sqrt(2)", "1.4142135623730951" }, { "Math.pow(2,0.5)", "1.4142135623730951" }, { "Math.log(Math.E)+Math.log10(1000)+Math.log2(8)", "7" }, { "Math.atan2(1,1)*4===Math.PI", "true" }, { "Math.exp(1)", "2.718281828459045" }, { "Math.hypot(3,4)", "5" }, { "let rr=Math.random(); rr>=0&&rr<1", "true" }, { "1e3.toString().length", "4" }, { "0.1*3", "0.30000000000000004" }, { "123.456", "123.456" }, { "1/7", "0.14285714285714285" }, { "9007199254740993", "9007199254740992" }, { "3.0e-10", "3e-10" },
    /* колекції, символи, генератори, async */
    { "let m=new Map([['a',1]]); m.set('b',2).delete('a'); m.size+[...m.keys()].join()", "1b" }, { "let mm=new Map; for(let i=0;i<1000;i++) mm.set(i,i); for(let i=0;i<1000;i+=2) mm.delete(i); mm.size+mm.get(501)+(mm.has(2)?1:0)", "1001" }, { "let mo=new Map, ko={}; mo.set(ko,'v'); mo.get(ko)+mo.get({})", "vundefined" }, { "let st=''; new Map([[1,2]]).forEach((v,k)=>st+=k+v); st", "3" }, { "Symbol('d').toString()+(Symbol.for('a')===Symbol.for('a'))", "Symbol(d)true" },
    { "function* gen(){let x=yield 1; try{ yield x*2 } finally { yield 'f' } return 9} let gi=gen(); [gi.next().value,gi.next(5).value,gi.next().value,JSON.stringify(gi.next())].join()", "1,10,f,{\"value\":9,\"done\":true}" }, { "function* fib(){let [a,b]=[0,1]; for(;;){yield a; [a,b]=[b,a+b]}} let fr=[]; for(const v of fib()){ if(v>50)break; fr.push(v)} fr.join()", "0,1,1,2,3,5,8,13,21,34" }, { "function* dg(){yield 1; let r=yield* sub1(); yield r} function* sub1(){yield 2; return 3} [...dg()].join()", "1,2,3" }, { "[...new String(\"ab\")].join()+[...Object(\"xy\")][1]", "a,by" }, { "let it={from:1,to:3,[Symbol.iterator](){let c=this.from,l=this.to;return{next:()=>c<=l?{value:c++,done:false}:{done:true}}}}; [...it].join()", "1,2,3" },
    { "let gt=(function*(){try{yield 1}catch(e){yield 'c'+e}})(); gt.next(); gt.throw('E').value", "cE" }, { "Date.UTC(2024,1,29)", "1709164800000" }, { "new Date(Date.UTC(2024,1,29,12,30,5)).toISOString()", "2024-02-29T12:30:05.000Z" }, { "new Date('2024-03-10').getDay()+''+new Date('2024-03-10T10:20:30Z').getMinutes()", "020" }, { "new Date(2024,0,31).getMonth()", "0" }, { "let dd=new Date(2024,0,31); dd.setMonth(1); dd.getDate()", "2" }, { "new Date('Mon, 25 Dec 1995 13:30:00 +0430').toISOString()", "1995-12-25T09:00:00.000Z" }, { "new Date(0).toUTCString()", "Thu, 01 Jan 1970 00:00:00 GMT" }, { "new Date(NaN)+''", "Invalid Date" }, { "new Date(1e12)-new Date(1e12-5)", "5" }, { "new Date(2024,4,9).toLocaleDateString('uk')", "09.05.2024" },
    /* решта */
    { "encodeURIComponent('а b&c')+decodeURIComponent('%D0%B0')", "%D0%B0%20b%26cа" }, { "try{decodeURIComponent('%')}catch(e){e.name}", "URIError" }, { "btoa('Hello')+atob('SGk=')", "SGVsbG8=Hi" }, { "let u=new URL('../x?a=1&b=2#h','http://h.com:80/a/b/c'); u.href+u.searchParams.get('b')", "http://h.com/a/x?a=1&b=2#h2" }, { "new URLSearchParams({q:'a b',x:'і'}).toString()", "q=a+b&x=%D1%96" }, { "(function f(){ return f() })", "function f(){ return f() }" }, { "try{(function f(){ return 1+f() })()}catch(e){e.name}", "RangeError" }, { "var und; und===undefined&&'und' in globalThis", "true" }, { "location.pathname+location.hash", "/dir/page.html#h" },
    { "a\n=\n1; a\n++\na\na", "2" }, { "let as=1\nlet bs=2\n;[as,bs].join()", "1,2" }, { "var let1=1; /re/.test('re')/1", "1" }, { "let {length}='abc'; length", "3" }, { "x=>x\n;5", "5" }, { "({}).constructor===Object&&[].constructor===Array&&'x'.constructor===String", "true" }, { "Array.prototype.slice.call({0:'a',1:'b',length:2}).join()", "a,b" }, { "let lbl=0; a: { lbl=1; break a; lbl=2 } lbl", "1" }, { "for(var ii=0,nn=3;ii<nn;ii++); ii", "3" }, { "!function(){}()", "true" }, { "+[]", "0" }, { "[10,1,3].toString()", "10,1,3" }, { "var o11={if:1,class:2}; o11.if+o11.class", "3" }, { "Object.getOwnPropertyDescriptor({get x(){return 1}},'x').set", "undefined" },
    { "structuredClone({a:[1,{b:2}]}).a[1].b", "2" }, { "new Intl.NumberFormat('uk',{style:'percent'}).format(0.256)", "26%" }, { "class Q{static #c=0; static inc(){return ++Q.#c}} Q.inc();Q.inc()", "2" }, { "let ob={a:1,get b(){return this.a+1}}; ({...ob,c:3}).b", "2" }, { "(()=>{let s='';for(const [k,v] of Object.entries({a:1}))s+=k+v;return s})()", "a1" }, { "[1,2,3].some(x=>x>2)&&[1,2].every(x=>x>0)", "true" }, { "tag`a${1}b`; function tag(s,...v){return s.raw.join('|')+v}", "a|b1" }, { "var e1=eval('1+1'); e1", "2" }, { "'use strict'; (function(){return this===undefined})()||true", "true" },
    { "with({a:1,b:{c:2}}){ var w1=a+b.c; a=5 } w1", "3" }, { "let ow={x:1,f(){return this===ow}}; let zz=9; with(ow){ x=zz; var rf=f(); var g9=()=>x } ow.x+''+rf+g9()", "9true9" },
    { "1..toFixed(1)+1.5.toFixed(0)+.5.toString()+5..constructor.name", "1.020.5Number" }, { "let im=''; import('x').catch(e=>im=e.name); typeof import.meta", "object" },
    /* DOM */
    { "document.getElementById('one').textContent", "First" }, { "document.querySelectorAll('ul > li.x').length+document.querySelector('li:nth-child(2)').innerHTML", "2<b>two</b>" }, { "let dv=document.createElement('div'); dv.id='new'; dv.className='a b'; dv.innerHTML='<p>x<br>y</p>'; document.body.appendChild(dv); document.getElementById('new').outerHTML", "<div id=\"new\" class=\"a b\"><p>x<br>y</p></div>" },
    { "let el=document.querySelector('#one'); el.classList.add('k'); el.classList.toggle('x'); el.classList.contains('k')+el.className", "truek" }, { "let e2=document.querySelector('#one'); e2.style.color='red'; e2.style.backgroundColor='blue'; e2.getAttribute('style')", "color: red; background-color: blue;" }, { "let n0=0; let e3=document.querySelector('b'); document.body.addEventListener('click',()=>n0+=10); e3.addEventListener('click',e=>{n0+=1;e.target===e3&&n0++}); e3.click(); n0", "12" },
    { "let e4=document.querySelector('li'); e4.parentNode.nodeName+e4.nextElementSibling.tagName+e4.children.length+e4.firstChild.nodeType", "ULLI03" }, { "let ul=document.querySelector('ul'); ul.insertBefore(document.createElement('li'),ul.firstChild); ul.removeChild(ul.lastElementChild); ul.children.length", "3" }, { "document.title+document.body.tagName+document.documentElement.tagName", "TBODYHTML" }, { "document.title='New'; document.querySelector('title').textContent", "New" }, { "let e5=document.createElement('input'); e5.value='v'; e5.type='checkbox'; e5.checked=true; e5.value+e5.checked", "vtrue" }, { "document.querySelector('[data-k]').dataset.k+document.querySelector('li') instanceof HTMLLIElement", "false" }, { "document.querySelector('li') instanceof HTMLElement&&document.querySelector('li') instanceof HTMLLIElement&&!(document.body instanceof HTMLLIElement)", "true" },
    { "let ev=0; document.querySelector('#btn').click(); globalThis.clicked", "yes" }, { "try{document.querySelector('!!')}catch(e){e.name}", "SyntaxError" }, { "let f=document.createDocumentFragment(); f.append('t',document.createElement('i')); document.body.append(f); document.body.lastChild.nodeName+f.childNodes.length", "I0" }, { "document.querySelector('ul').contains(document.querySelector('b'))", "true" }, { "document.querySelector('b').closest('ul').tagName", "UL" }, { "let c=document.querySelector('ul').cloneNode(true); c.children.length+''+(c.parentNode===null)", "3true" },
    /* Proxy, Reflect, Symbol */
    { "let log=[]; let p=new Proxy({a:1},{get(t,k,r){log.push('g'+String(k)); return Reflect.get(t,k,r)},set(t,k,v,r){log.push('s'+k); return Reflect.set(t,k,v,r)},has(t,k){log.push('h'+k); return k in t},deleteProperty(t,k){log.push('d'+k); return delete t[k]}}); p.b=p.a+1; 'b' in p; delete p.a; log.join()+'|'+p.b+'|'+Object.keys(p)", "ga,sb,hb,da|2|b" },
    { "let pa=new Proxy([1,2,3],{}); [Array.isArray(pa),pa.length,pa.map(x=>x*2).join('-'),[...pa].length,JSON.stringify(pa),[0].concat(pa).length,(pa.push(4),pa.length),pa.indexOf(3),pa instanceof Array,Object.prototype.toString.call(pa)].join()", "true,3,2-4-6,3,[1,2,3],4,4,2,true,[object Array]" },
    { "let pf=new Proxy(function(a,b){return a+b},{apply(t,s,a){return t(...a)*10},construct(t,a){return {n:a.length}}}); [typeof pf,pf(1,2),new pf(1,2,3).n,pf.call(null,2,2)].join()", "function,30,3,40" },
    { "let po=new Proxy({x:1,y:2},{ownKeys(){return ['x','z']},getOwnPropertyDescriptor(t,k){return {value:1,enumerable:k==='x',configurable:true}}}); let fi=[]; for(let k in po) fi.push(k); [Object.keys(po),fi,JSON.stringify({...po}),Object.getOwnPropertyNames(po)].join('|')", "x|x|{\"x\":1}|x,z" },
    { "let base={get full(){return this.n+'!'},set nm(v){this.n=v}}; let rp=new Proxy(base,{get:(t,k,r)=>Reflect.get(t,k,r),set:(t,k,v,r)=>Reflect.set(t,k,v,r)}); rp.nm='q'; let ch=Object.create(rp); ch.own=5; [rp.full,ch.full,ch.own,Reflect.has(ch,'nm')].join()", "q!,q!,5,true" },
    { "let rv=Proxy.revocable({a:1},{}); let ra=rv.proxy.a; rv.revoke(); try{rv.proxy.a}catch(e){ra+e.name}", "1TypeError" },
    { "try{ 'use strict'; new Proxy({},{set(){return false}}).a=1; 'no' }catch(e){e.name}", "TypeError" },
    { "[Reflect.set(Object.freeze({a:1}),'a',2),Reflect.set({},'a',2),Reflect.deleteProperty({a:1},'a'),Reflect.get({get a(){return this.b}},'a',{b:9})].join()", "false,true,true,9" },
    { "class K{constructor(){return new Proxy(this,{get:(t,k)=>k in t?t[k]:'dyn_'+String(k)})} m(){return this.zed}} let kk=new K(); [kk.m(),kk.foo,kk instanceof K].join()", "dyn_zed,dyn_foo,true" },
    { "let act=null,deps=new Map(); let reactive=o=>new Proxy(o,{get(t,k,r){ if(act){ let s=deps.get(k)||new Set(); s.add(act); deps.set(k,s) } let v=Reflect.get(t,k,r); return v&&typeof v==='object'?reactive(v):v },set(t,k,v,r){ let ok=Reflect.set(t,k,v,r); (deps.get(k)||[]).forEach(f=>f()); return ok }}); let st=reactive({n:1,list:[1]}),seen=[]; act=()=>seen.push(st.n+':'+st.list.length); act(); act=null; st.n=5; st.list.push(7); seen.join()", "1:1,5:1,5:2" },
    { "[String(Symbol('x')),String(Symbol()),String(Object(Symbol('q'))),`${String(Symbol.iterator)}`].join()", "Symbol(x),Symbol(),Symbol(q),Symbol(Symbol.iterator)" },
    /* двійкові дані, перевизначення властивостей, полотно */
    { "let bf=new ArrayBuffer(8), dv=new DataView(bf), u8=new Uint8Array(bf); dv.setUint16(0,258); dv.setInt32(4,-2,true); [u8.join('.'),dv.getUint16(0),dv.getUint16(0,true),dv.getInt32(4,true),dv.getUint8(1),bf.byteLength].join()", "1.2.0.0.254.255.255.255,258,513,-2,2,8" },
    { "let f4=new Float32Array([1.5,-2]); let fb=new Uint8Array(f4.buffer); let d8=new DataView(new ArrayBuffer(8)); d8.setFloat64(0,Math.PI); [fb.join('.'),d8.getFloat64(0)===Math.PI,d8.getUint8(0),new Uint8Array([300,-1,2.7]).join('.'),new Uint8ClampedArray([300,-1,2.7]).join('.'),new Int16Array([40000])[0]].join()", "0.0.192.63.0.0.0.192,true,64,44.255.2,255.0.3,-25536" },
    { "let ub=new Uint8Array([1,2,3,4]); ub[0]=9; let vw=new DataView(ub.buffer); vw.setUint8(1,7); let u4=new Uint16Array(ub.buffer,2,1); [ub.join('.'),vw.getUint8(0),u4[0],ub.buffer.slice(1,3).byteLength,ArrayBuffer.isView(ub),ArrayBuffer.isView([])].join()", "9.7.3.4,9,1027,2,true,false" },
    { "try{ new DataView(new ArrayBuffer(2)).getInt32(0) }catch(e){ e.name }", "RangeError" },
    { "Object.defineProperty(RegExp.prototype,'flags',{configurable:true,get(){return (this.global?'g':'')+(this.ignoreCase?'i':'')}}); 'aXbx'.replace(/x/gi,'-')+/q/gi.flags", "a-b-gi" },
    { "let dp={}; Object.defineProperty(dp,'k',{value:1}); Object.defineProperty(dp,'k',{value:1}); let bad=[]; for(let d of [{value:2},{enumerable:true},{configurable:true},{writable:true},{get(){}}]) try{ Object.defineProperty(dp,'k',d); bad.push(0) }catch(e){ bad.push(1) } class CP{}; Object.defineProperty(CP,'prototype',{writable:false}); bad.join('')", "11111" },
    { "let cv=document.createElement('canvas'), c2=cv.getContext('2d'); c2.fillRect(0,0,1,1); [cv.getContext('2d')===c2,cv.getContext('webgl'),c2.getImageData(0,0,2,2).data.length,c2.measureText('abc').width>5].join()", "true,,16,true" },
    { "let lt; addEventListener('load',e=>{lt=e.target===document}); dispatchEvent(new Event('load')); lt", "true" },
    { "let se=document.createElement('style'); se.textContent='a{color:red} @media print{b{x:y}}'; let no=se.sheet; document.body.appendChild(se); let sh=se.sheet; sh.insertRule('.z{content:\"}\"}',sh.cssRules.length); sh.insertRule('i{}',0); [no,sh===se.sheet,sh.cssRules.length,sh.cssRules[1].selectorText,sh.cssRules[2].type,sh.ownerNode===se,document.styleSheets.some(x=>x===sh)].join()", ",true,4,a,4,true,true" },
    { "let an=document.createElement('div'); an.setAttribute('data-q','5'); let am=an.attributes; am.getNamedItem('data-q').value='6'; [am.length,am.getNamedItem('nope'),am.item(0).name,an.getAttribute('data-q'),am.removeNamedItem('data-q').name,an.attributes.length].join()", "1,,data-q,6,data-q,0" },
    { "let fo=document.createElement('form'); fo.innerHTML='<input name=key value=v1><input name=length value=z><select id=sl></select>'; [fo.elements.key.value,fo.elements.length,fo.elements.sl.localName,fo.elements['nope']].join()", "v1,3,select," },
    /* класи, яких сподіваються сайти */
    { "let sv=document.createElement('div'); sv.innerHTML='<svg><path d=M0></path><g><rect></rect></g></svg><p>x</p>'; let pa=sv.querySelector('path'); [pa instanceof SVGPathElement, pa instanceof SVGElement, pa instanceof SVGGeometryElement, pa instanceof SVGRectElement, sv.querySelector('p') instanceof SVGElement, pa.namespaceURI.slice(-3), sv.namespaceURI.slice(-5)].join()", "true,true,true,false,false,svg,xhtml" },
    { "SVGPathElement.prototype.createSeg=function(){return 5}; typeof SVGPathElement.prototype.createSeg", "function" },
    { "let td=document.createElement('td'); [td instanceof HTMLTableCellElement, td instanceof HTMLTableRowElement, td instanceof HTMLElement, document.createElement('h2') instanceof HTMLHeadingElement].join()", "true,false,true,true" },
    { "let ff=new FontFace('My','url(x.woff)',{weight:'700'}); document.fonts.add(ff); ff.load(); [ff.family,ff.weight,ff.status,document.fonts.has(ff),document.fonts.size,document.fonts.check('12px My')].join()", "My,700,loaded,true,1,true" },
    { "try{ throw new DOMException('no','AbortError') }catch(e){ [e.name,e.message,e.code,e instanceof Error,e instanceof DOMException].join() }", "AbortError,no,20,true,true" },
    { "let ac=new AbortController(), hit=0; ac.signal.addEventListener('abort',()=>hit++); ac.abort(); ac.abort(); [hit,ac.signal.aborted,ac.signal.reason.name,ac.signal instanceof AbortSignal,AbortSignal.abort().aborted].join()", "1,true,AbortError,true,true" },
    { "let rr=new DOMRect(1,2,-10,20); [rr.left,rr.right,rr.top,rr.bottom,rr instanceof DOMRectReadOnly,JSON.stringify(rr)].join()", "-9,1,2,22,true,{\"x\":1,\"y\":2,\"width\":-10,\"height\":20}" },
    { "let tw0=document.createElement('div'); tw0.innerHTML='<b>a</b>t<i>c<u>d</u></i>'; let w1=document.createTreeWalker(tw0,NodeFilter.SHOW_ELEMENT), o1=[]; while(w1.nextNode()) o1.push(w1.currentNode.nodeName); let w2=document.createTreeWalker(tw0,NodeFilter.SHOW_ELEMENT,{acceptNode:n=>n.nodeName==='I'?NodeFilter.FILTER_REJECT:NodeFilter.FILTER_ACCEPT}), o2=[]; while(w2.nextNode()) o2.push(w2.currentNode.nodeName); let w3=document.createNodeIterator(tw0,4), o3='', x3; while(x3=w3.nextNode()) o3+=x3.data; o1+'|'+o2+'|'+o3", "B,I,U|B|atcd" },
    { "let q0=document.createElement('div'); q0.innerHTML='<b>a</b><i><u>d</u></i><s></s>'; let w4=document.createTreeWalker(q0,1); while(w4.nextNode()); let o4=[w4.currentNode.nodeName]; while(w4.previousNode()) o4.push(w4.currentNode.nodeName); o4.join()", "S,U,I,B,DIV" },
    { "let cs=document.querySelector('#one'); cs.setAttribute('style','color:red;margin-left:3px'); let c1=getComputedStyle(cs); [typeof c1.getPropertyValue('color'), 'marginLeft' in c1, c1.length>50, getComputedStyle(cs)!==null].join()", "string,true,true,true" },
    { "[new PopStateEvent('popstate',{state:7}).state,new StorageEvent('storage',{key:'k'}).key,new DragEvent('drop') instanceof MouseEvent].join()", "7,k,true" },
    { "[history instanceof History,localStorage instanceof Storage,navigator instanceof Navigator,window instanceof Window,isSecureContext,screen.width>=1024,visualViewport.scale].join()", "true,true,true,true,true,true,1" },
    { "let ce=document.createElement('div'); ce.contentEditable='true'; ce.draggable=true; [ce.contentEditable,ce.draggable,ce.getAttributeNode('draggable').value,ce.hasAttributeNS(null,'draggable'),document.doctype.name].join()", "true,true,true,true,html" },
    { "'a-b-c'.replace(/-(\\w)/g,(m,c)=>c.toUpperCase())+[0,1,2].map(()=>getComputedStyle(document.body).backgroundColor===getComputedStyle(document.body)['background-color']).join()", "aBCtrue,true,true" },
};
static const char *PAGE = "<title>T</title><body><p id=one class=x>First</p><ul><li class=x>1<li class=x><b>two</b><li data-k=v>3</ul><button id=btn onclick=\"clicked='yes'\">B</button>";

static void table(void) {
    int bad = 0;
    for (uint32_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        struct js *j = start(PAGE, 64u << 20);
        const char *r = js_eval_str(j, T[i].src);
        if (strcmp(r, T[i].want)) { printf("FAIL js: %s\n   got: %s\n  want: %s\n", T[i].src, r, T[i].want); bad++; }
        finish(j);
    }
    if (bad) { printf("%d of %d failed\n", bad, (int)(sizeof T / sizeof T[0])); exit(1); }
    printf("js: %d expressions ok\n", (int)(sizeof T / sizeof T[0]));
}
static void expect_log(const char *what, const char *want) { if (strcmp(logbuf, want)) { printf("FAIL %s\n got: %s\nwant: %s\n", what, logbuf, want); exit(1); } }

static void async(void) {
    struct js *j = start("<body>", 64u << 20);
    const char *s = "console.log('a'); Promise.resolve().then(()=>console.log('c')).then(()=>{throw new Error('z')}).catch(e=>console.log(e.message)).finally(()=>console.log('fin'));"
        "setTimeout(()=>console.log('t2'),20); setTimeout(()=>console.log('t1'),5); let n=0; const id=setInterval(()=>{console.log('i'+n); if(++n==2) clearInterval(id)},30);"
        "async function f(x){ console.log('in'); const v=await new Promise(r=>setTimeout(()=>r(x*2),50)); try{ await Promise.reject('no') }catch(e){ console.log(e) } return v+1 }"
        "f(4).then(v=>console.log('f='+v)); (async()=>{ for(const x of [1,2]) console.log('w'+await x) })(); Promise.all([1,Promise.resolve(2)]).then(a=>console.log(a.join())); console.log('b');";
    js_run(j, s, (uint32_t)strlen(s), "async");
    for (int i = 0; i < 200; i++) { clock_ms += 5; if (js_timers(j) < 0) break; }
    expect_log("async", "a\nin\nb\nc\nw1\nw2\n1,2\nz\nfin\nt1\nt2\ni0\nno\nf=9\ni1\n");
    logbuf[0] = 0;
    js_run(j, "Promise.reject(new Error('lost'))", 33, "p");
    if (!strstr(logbuf, "Uncaught Error: lost")) { printf("FAIL unhandled: %s\n", logbuf); exit(1); }
    finish(j);
    printf("js: promises, timers, async ok\n");
}
static void memory(void) {
    struct js *j = start("<body><div id=d></div>", 48u << 20);
    const char *s = "let keep=[]; for(let i=0;i<300000;i++){ let o={i,s:'str'+i,a:[i,i+1]}; o.self=o; if(i%30000==0) keep.push(o) } let t=0; for(const o of keep) t+=o.a[1]+o.s.length+o.self.i; t";
    steps = -100000;
    const char *r = js_eval_str(j, s);
    if (strcmp(r, "2700092")) { printf("FAIL gc: %s\n", r); exit(1); }
    r = js_eval_str(j, "function* g(){ let big={v:7}; for(let i=0;i<50;i++){ yield i } return big.v } let gs=[]; for(let i=0;i<60;i++){ let x=g(); x.next(); gs.push(x) } let junk=''; for(let i=0;i<200000;i++) junk='x'+i; let q=0; for(const x of gs){ let e; while(!(e=x.next()).done); q+=e.value } q");
    if (strcmp(r, "420")) { printf("FAIL gc generators: %s\n", r); exit(1); }
    r = js_eval_str(j, "let d=document.getElementById('d'); for(let i=0;i<20000;i++){ let e=document.createElement('p'); e.textContent='row'+i; d.appendChild(e); if(i>5) d.removeChild(d.firstChild) } let kept=document.createElement('b'); kept.innerHTML='<i>deep</i>'; let inner=kept.firstChild; kept=null; for(let i=0;i<200000;i++) junk={i}; d.children.length+inner.parentNode.outerHTML");
    if (strcmp(r, "6<b><i>deep</i></b>")) { printf("FAIL gc dom: %s\n", r); exit(1); }
    if (d.nnodes > 60000) { printf("FAIL: %u nodes left\n", d.nnodes); exit(1); }
    r = js_eval_str(j, "function fibo(n){return n<2?n:fibo(n-1)+fibo(n-2)} fibo(22)");
    if (strcmp(r, "17711")) { printf("FAIL fib: %s\n", r); exit(1); }
    finish(j);
    j = start("<body>", 24u << 20);                                          /* пам'ять скінчиться - рушій має зупинитись, а не впасти */
    steps = -1000000;
    r = js_eval_str(j, "let a=[]; for(;;) a.push({x:[1,2,3],s:'q'.repeat(100)+a.length})");
    if (!js_dead(j) || !strstr(logbuf, "Out of memory")) { printf("FAIL oom: %s %s\n", r, logbuf); exit(1); }
    finish(j);
    j = start("<body>", 24u << 20);
    r = js_eval_str(j, "try{ for(;;){} }catch(e){ 'caught' } finally { for(;;){} }");      /* завислий скрипт зупиняється, і перехопити це не можна */
    if (!js_dead(j)) { printf("FAIL endless: %s\n", r); exit(1); }
    finish(j);
    printf("js: gc, out of memory, endless loop ok\n");
}
static void fuzz(int rounds) {
    static const char *const bits[] = { "function", "(", ")", "{", "}", "[", "]", "=>", "=", "==", "+", "-", "*", "/", "`", "${", "'", "\"", ";", ",", ".", "?.", "...", "a", "b", "let ", "const ", "var ", "class ", "extends ", "super", "this", "new ", "return ", "yield ", "await ", "async ", "for", "while", "if", "else ", "of ", "in ",
        "try", "catch", "finally", "throw ", "switch", "case ", "default:", "break", "continue", "1", "0.5e", "'x'", "/a(b|c)*[/", "\\u0041", "\\", "\n", "get ", "set ", "static ", "#p", "null", "undefined", "Object", "Array", ".prototype", ".length", ".constructor", ".map", ".call", "JSON.stringify", "document", ".body", ".innerHTML", ".children[0]", ".remove()", ".click()", "function*", "?", ":", "??", "&&", "!", "typeof ", "delete ", "instanceof ", "0xF", "//", "/*", "*/", "\xD0", "\xE2\x82" };
    struct js *j = start(PAGE, 32u << 20);
    for (int it = 0; it < rounds; it++) {
        char b[600]; uint32_t n = 0;
        if (rand() % 3 == 0) {                                               /* зіпсувати справжню програму */
            const char *s = T[(uint32_t)rand() % (sizeof T / sizeof T[0])].src;
            n = (uint32_t)strlen(s); if (n > 500) n = 500;
            memcpy(b, s, n);
            for (int k = rand() % 4; k >= 0 && n; k--) { uint32_t p = (uint32_t)rand() % n; if (rand() % 2) b[p] = (char)(rand() % 127 + 1); else { uint32_t c = (uint32_t)rand() % 6; if (p + c > n) c = n - p; memmove(b + p, b + p + c, n - p - c); n -= c; } }
        } else while (n < 80 + (uint32_t)rand() % 300) { const char *t = bits[(uint32_t)rand() % (sizeof bits / sizeof bits[0])]; uint32_t k = (uint32_t)strlen(t); if (n + k > 590) break; memcpy(b + n, t, k); n += k; }
        b[n] = 0;
        char *e = malloc(n + 1); memcpy(e, b, n + 1);                         /* рівно стільки байтів: ASan побачить вихід за край */
        logbuf[0] = 0; steps = 2700;
        js_eval_str(j, e);
        clock_ms += 50; js_timers(j);
        free(e);
        if (js_dead(j) || it % 200 == 199) { finish(j); j = start(PAGE, 32u << 20); }
    }
    finish(j);
    printf("js: fuzz ok\n");
}
int main(int argc, char **argv) {
    if (argc > 1) { verbose = 1; struct js *j = start(PAGE, 64u << 20); printf("%s\n", js_eval_str(j, argv[1])); finish(j); return 0; }
    srand(5);
    table(); async(); memory(); fuzz(4000);
    return 0;
}
