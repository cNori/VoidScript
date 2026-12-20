#include "Internal/LoweringSupport.h"
using namespace VoidScriptLoweringDetail;

void NodeLowerer::BindOperands(AssemblyProgram& program)
{
    using K = AssemblyProgram::StorageKind;
    program.Operands.Clear();
    for (size_t i = 0; i < program.Code.Count(); ++i)
        for (size_t p = 0; p < program.Code[i].Paramiters.Count(); ++p)
        {
            const auto& instruction = program.Code[i];
            const auto& text = instruction.Paramiters[p].ParamiterText;
            AssemblyProgram::Operand ref;
            ref.Instruction = i;
            ref.Argument = p;
            const auto& resolved = instruction.Paramiters[p];
            if (instruction.Kind == I::Label)
                ref.Kind = K::Label;
            else if (resolved.Operand == I::OperandKind::Value || resolved.Operand == I::OperandKind::ConstantArray)
            {
                ref.Kind = K::Literal;
                ref.Declaration = resolved.StorageDeclaration;
            }
            else if (resolved.Operand == I::OperandKind::Label)
                ref.Kind = K::Label;
            else if (resolved.Operand == I::OperandKind::Node || resolved.Operand == I::OperandKind::Event)
                ref.Kind = K::Callable;
            else if (instruction.Kind == I::Call && p == 0)
                ref.Kind = K::Callable;
            else if ((instruction.Kind == I::Jump && p + 1 == instruction.Paramiters.Count()) ||
                     instruction.Kind == I::Link)
                ref.Kind = K::Label;
            else if (text.Equals(Text("this")) && program.ReceiverType.Length())
                ref.Kind = K::Receiver;
            else if (AssemblyRegister::HasSyntax(text))
            {
                ref.Kind = K::Register;
                ref.Declaration = instruction.Paramiters[p].StorageDeclaration;
            }
            else if (Immediate(text))
                ref.Kind = K::Literal;
            else
            {
                for (size_t s = 0; s < program.Slots.Count(); ++s)
                    if (program.Slots[s].Name.Equals(text))
                    {
                        ref.Index = s;
                        ref.Kind = K::Local;
                        ref.Declaration = program.Slots[s].Declaration;
                        for (size_t n = 0; n < program.Parameters.Count(); ++n)
                            if (program.Parameters[n].Name.Equals(program.Slots[s].SourceName))
                            {
                                ref.Kind = K::Parameter;
                                ref.Index = n;
                                ref.Declaration = program.Parameters[n].Declaration;
                                break;
                            }
                        break;
                    }
                if (ref.Kind == K::Unresolved)
                    for (size_t f = 0; f < program.Fields.Count(); ++f)
                    {
                        const auto& field = program.Fields[f];
                        Text name = field.IsGlobal ? field.Name
                                                   : (program.ReceiverType.Length() ? Text("this.") : program.Owner);
                        if (!field.IsGlobal)
                        {
                            if (!program.ReceiverType.Length())
                                name.Append(".");
                            name.Append(field.Name.CStr());
                        }
                        if (text.Equals(name))
                        {
                            ref.Kind =
                                field.IsGlobal || !program.ReceiverType.Length() ? K::LibraryField : K::InstanceField;
                            ref.Index = f;
                            ref.Declaration = program.Fields[f].Declaration;
                            break;
                        }
                    }
            }
            program.Operands.Add(ref);
        }
}
