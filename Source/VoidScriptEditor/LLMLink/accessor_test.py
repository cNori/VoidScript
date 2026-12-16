"""Exercise native bound-accessor inlining through the LLMLink API."""
from pathlib import Path
import sys
from client import Client

here=Path(__file__).parent
exe=sys.argv[1] if len(sys.argv)>1 else str(here/'bin/LLMLink.exe')
caller='''asm Use(out int value) {
move r0,99; call G.Level.set,5; call G.Level.get,temp;
add r1,r0,1; load r2,temp; add r3,r2,r1; store r3,value; ret;
}'''
getter=dict(symbol='G.Level.get',receiver='this',storage='level',kind='get',
    source='asm Getter(out int value) { load r0,level; store r0,value; ret; }',declaration='Getter')
setter=dict(symbol='G.Level.set',receiver='this',storage='level',kind='set',writable=True,
    source='asm Setter(in int value) { load r0,value; store r0,level; ret; }',declaration='Setter')
with Client([exe]) as client:
    def run(accessors,source=caller):
        return client.call('assembly.inlineAccessors',dict(source=source,declaration='Use',receiver='this',accessors=accessors))
    result=run([getter,setter]); assert result['ok'] and result['inlined']==2,result
    code=result['optimizedAssembly']
    assert 'call G.Level.' not in code and 'load r4, level;' in code and 'move r4, 5;' in code,code
    assert 'move r0, 99;' in code and 'add r1, r0, 1;' in code
    assert len(result['sourceMap'])==len(code.splitlines())
    assert any(origin['node']=='G.Level.get' for origin in result['sourceMap'])
    mismatch=run([dict(getter,receiver='other'),dict(setter,receiver='other')])
    assert mismatch['ok'] and mismatch['inlined']==0 and 'call G.Level.get' in mismatch['optimizedAssembly']
    custom=run([getter,dict(setter,source='asm Setter(in int value) { load r0,value; store r0,level; call Host.Trace; ret; }')])
    assert custom['ok'] and custom['inlined']==1 and 'call G.Level.set' in custom['optimizedAssembly']
    readonly=run([getter,dict(setter,writable=False)])
    assert readonly['ok'] and readonly['inlined']==1
    saturated='asm Use(out int value) { '+''.join(f'move r{i},0;' for i in range(100))+'call G.Level.get,value; ret; }'
    pressure=run([getter],saturated)
    assert pressure['ok'] and pressure['inlined']==0 and 'call G.Level.get' in pressure['optimizedAssembly']
    duplicate=run([getter,getter]); assert not duplicate['ok']
    unbound=client.call('assembly.inlineAccessors',dict(source=caller,declaration='Use',accessors=[getter]))
    assert not unbound['ok']
print('ACCESSOR_INLINE_PASS: getters/setters, caller register preservation, source maps, receiver binding, custom/readonly fallback and register pressure')
