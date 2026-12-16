"""Source/editor checks for the current high-level Tetris example."""
from pathlib import Path
import re
from client import Client

here = Path(__file__).parent
root = here.parents[2]
fixture = root / 'Tests/Reference/Legacy/Examples/HL-Tetris.VoidScript.txt'
raw = fixture.read_bytes()
source = raw.decode('utf-8')
game_source = source[source.index('graph HLTetrisGame'):]
assert not re.search(r'\basm\b|\br\d+\b', game_source)
assert not re.search(r'\b(if|for|while|switch)\s*\(', game_source)
assert not re.search(r'^\s*[A-Za-z_]\w*\s*=(?!=)', game_source, re.M)
assert 'library Int' not in source and 'library Float' not in source
assert 'event Poll(' not in source

with Client([str(here / 'bin/LLMLink.exe')]) as client:
    def call(method, **params):
        result = client.call(method, params)
        assert result['ok'], (method, result)
        return result

    for variant in (source, source.replace('\r\n', '\n'), source.rstrip('\r\n')):
        result = call('source.generate', source=variant)
        assert result['source'] == variant and result['diagnostics'] == []
    call('graph.open', source=source)
    for name, args, qualified in (
        ('Branch', ['bool'], 'FlowControl.Branch'),
        ('Sequence', [], 'FlowControl.Sequence'),
        ('For', ['int', 'int'], 'Flow.For'),
        ('Loop', [], 'Flow.Loop'),
        ('int.GreaterEqual', ['int', 'int'], 'int.GreaterEqual'),
        ('bool.Or', ['bool', 'bool'], 'bool.Or'),
        ('float.Cast', ['int'], 'float.Cast'),
    ):
        result = call('node.resolve', source=source, declaration=name, arguments=args)
        assert result['qualifiedName'] == qualified
    call('assembly.validate', source=source, declaration='FlowControl.Branch')
    sequence = call('node.assembly', source=source, declaration='FlowControl.Sequence', arrayCounts={'then': 9})
    assert '#for' not in sequence['rawAssembly']
    members = call('graph.members', owner='HLTetrisGame')['members']
    nodes = [m['name'] for m in members if m['kind'] == 'node']
    properties = [m['name'] for m in members if m['kind'] == 'property']
    assert len(nodes) == 22 and len(properties) == 5
    assert {'main', 'Make', 'Copy', 'Destroy', 'Tick', 'Draw'} <= set(nodes)
    for name in nodes + [p + '.get' for p in properties]:
        built = call('node.build', source=source, declaration='HLTetrisGame.' + name)['source']
        assert built in source and not re.search(r'\basm\b', built), name
    for owner in ('TetrisHost', 'TetrisBuffer', 'Flow'):
        for member in call('graph.members', owner=owner)['members']:
            if member['kind'] in ('node', 'event'):
                assert call('node.build', source=source, declaration=owner+'.'+member['name'])['source'] in source
    main = call('node.build', source=source, declaration='HLTetrisGame.main')['source']
    tick = call('node.build', source=source, declaration='HLTetrisGame.Tick')['source']
    draw = call('node.build', source=source, declaration='HLTetrisGame.Draw')['source']
    assert 'Make();' in main and 'Loop(' not in main
    assert 'Update(deltaTime);' in tick and 'Render(' not in tick
    assert 'Render();' in draw
    # Keep the existing source-editing regression against the shared standard API.
    # graph.* RPC edits the supplied document only; include the library in this
    # temporary editor document rather than duplicating it in the saved game.
    standard = (root / 'Content/Standard/Standard.VoidScript').read_text(encoding='utf-8')
    call('graph.open', source=standard+'\n'+source)
    call('graph.addNode', owner='HLTetrisGame.Start', declaration='int.Assign', name='testReset', inputs={'target': 'score', 'value': '0'})
    edited = call('graph.generate')['source']
    assert 'node testReset = int.Assign(score, 0);' in edited
    assert call('source.generate', source=edited)['source'] == edited
    call('graph.removeNode', owner='HLTetrisGame.Start', node='testReset')
    assert 'node testReset =' not in call('graph.generate')['source']
    # Native macro binding is still unavailable. Keep that boundary explicit.
    lowered = client.call('source.lower', {'source': source})
    assert not lowered['ok'] and 'Macro expansion/binding is required' in lowered['error'], lowered
assert fixture.read_bytes() == raw
print('HL_TETRIS_MODEL_PASS 22 nodes, 5 properties; standard overload lookup, exec-array expansion, exact round trips and graph edits')
