"""Wildcard specialization previews; does not extend the fixed memory ISA."""
from pathlib import Path
from client import Client

here=Path(__file__).parent
source='''[Label("any.Type")]
asm AlocArray(in const wildcard any,in int Size,out int Address)
{
    load r1,Size;
    new r0,any.Type[r1];
    store r0,Address;
    ret;
}
'''
with Client([str(here/'bin/LLMLink.exe')]) as client:
    def specialize(kind):
        result=client.call('node.specialize',dict(source=source,declaration='AlocArray',arguments=[kind,'int']))
        assert result['ok'],result
        return result
    integer=specialize('int');floating=specialize('float');runtime=specialize('wildcard')
    assert 'in const int any' in integer['source'] and 'new r0,int[r1];' in integer['source']
    assert 'in const float any' in floating['source'] and 'new r0,float[r1];' in floating['source']
    assert integer['specializationKey']!=floating['specializationKey']
    assert not integer['runtimeDispatch'] and runtime['runtimeDispatch']
    assert 'any.Type[r1]' in runtime['source'] and not runtime['specializationKey']
    assert '[Label("any.Type")]' in integer['source']
    roundtrip=client.call('source.generate',dict(source=source))
    assert roundtrip['ok'] and roundtrip['source']==source
    missing=client.call('node.specialize',dict(source=source,declaration='AlocArray',arguments=['UnknownType','int']))
    assert not missing['ok'] and 'unresolved' in missing['error']
    # Preview generation does not declare this allocation form executable.
    asm=client.call('node.assembly',dict(source=integer['source'],declaration='AlocArray'))
    assert not asm['ok'],asm
print('WILDCARD_PROTOCOL_PASS concrete any.Type substitution, dynamic dispatch marker, stable type keys, source preservation and unchanged memory validation')
