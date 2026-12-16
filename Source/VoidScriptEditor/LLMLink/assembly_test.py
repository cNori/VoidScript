"""Exercise the editor-facing lowering API against a persistent LLMLink host."""
import sys
from pathlib import Path

link = Path(__file__).resolve().parent
sys.path.insert(0, str(link))
from client import Client

exe = sys.argv[1] if len(sys.argv) > 1 else str(link / 'bin' / 'LLMLink.exe')
source = '''
asm Add(in int A, in int B, out int value) pure { load r0,A; load r1,B; add r2,r0,r1; store r2,value; ret; }
asm Mul(in int A, in int B, out int value) pure { load r0,A; load r1,B; mul r2,r0,r1; store r2,value; ret; }
asm Assign(in int& target, in int value) { load r0,value; store r0,target; ret; }
event Log(in int value);
node Compute(in int a, in int b, out int result) {}
node Caller(in int a) {}
asm Branch(in exec execute, in int condition, out exec yes, out exec no) {
execute: load r0,condition; jump r0,yes; load r0,condition; equal r0,r0,0; jump r0,no; ret;
}
node Pending(out int value) { Assign(value,1); }
macro PendingMacro(in exec execute, out exec done) {}
'''

def ok(client, method, **params):
    result = client.call(method, params)
    assert result.get('ok'), result
    return result

with Client([exe]) as client:
    ok(client, 'graph.open', source=source)
    for declaration, name, inputs in [
        ('Add', 'sum', {'A': 'a', 'B': 'b'}),
        ('Mul', 'product', {'A': 'sum.value', 'B': '2'}),
        ('Assign', 'write', {'target': 'result', 'value': 'product.value'}),
    ]:
        ok(client, 'graph.addNode', owner='Compute', declaration=declaration, name=name, inputs=inputs)
    document = ok(client, 'graph.generate')['source']
    view = ok(client, 'graph.assembly', owner='Compute', node='product')
    assert view['stats']['before'] == 12 and view['stats']['after'] == 12, view
    assert 'mul ' in view['selection']['optimizedAssembly'], view
    assert len(view['sourceMap']) == 12 and len(view['rawSourceMap']) == 12
    assert any(slot['sourceName'] == 'product.value' for slot in view['slots'])
    assert ok(client, 'graph.generate')['source'] == document
    raw = ok(client, 'graph.assembly', owner='Compute', optimize=False)
    assert raw['rawAssembly'] == raw['optimizedAssembly']
    assert raw['stats']['before'] == raw['stats']['after'] == 12
    ok(client, 'graph.setInput', owner='Compute', node='product', pin='B', expression='3')
    changed = ok(client, 'graph.assembly', owner='Compute')
    assert changed['optimizedAssembly'] != view['optimizedAssembly']
    ok(client, 'graph.addNode', owner='Caller', declaration='Log', name='log', inputs={'value': 'a'})
    calls = ok(client, 'graph.assembly', owner='Caller')
    assert len(calls['callees']) == 1 and calls['callees'][0]['displayName'] == 'Log', calls
    assert 'call __vs_callee0' in calls['optimizedAssembly']
    branch = ok(client, 'node.assembly', source=source, declaration='Branch')
    assert branch['entries'] == ['execute'] and branch['execOutputs'] == ['yes', 'no']
    assert branch['optimizedAssembly'].count('ret;') == 1, branch
    for declaration, error in [('Pending', 'bind'), ('PendingMacro', 'Macro')]:
        result = client.call('node.assembly', dict(source=source, declaration=declaration))
        assert not result['ok'] and error in result['error'], result
    for params in [dict(owner='Compute', optimize='yes'), dict(owner='Compute', node='missing')]:
        assert not client.call('graph.assembly', params)['ok']
print('PASS: node/graph assembly previews, selection maps, optimization toggle, edits, typed calls and explicit failures')
