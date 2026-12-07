#include "frontend/GrassSema.h"
#include <algorithm>

namespace grass::sema {

SemaType GrassSema::checkExpr(const ExprAST* expr) {
    if (!expr) return SemaType::Unknown();

    switch (expr->node_kind) {
        case NodeKind::LiteralExpr:
            return checkLiteralExpr(static_cast<const LiteralExprAST*>(expr));
        case NodeKind::VariableExpr:
            return checkVariableExpr(static_cast<const VariableExprAST*>(expr));
        case NodeKind::BinaryExpr:
            return checkBinaryExpr(static_cast<const BinaryExprAST*>(expr));
        case NodeKind::UnaryExpr:
            return checkUnaryExpr(static_cast<const UnaryExprAST*>(expr));
        case NodeKind::PostfixExpr:
            return checkPostfixExpr(static_cast<const PostfixExprAST*>(expr));
        case NodeKind::CallExpr:
            return checkCallExpr(static_cast<const CallExprAST*>(expr));
        case NodeKind::MemberAccessExpr:
            return checkMemberAccessExpr(static_cast<const MemberAccessExprAST*>(expr));
        case NodeKind::IndexExpr:
            return checkIndexExpr(static_cast<const IndexExprAST*>(expr));
        case NodeKind::ArrayLiteralExpr:
            return checkArrayLiteralExpr(static_cast<const ArrayLiteralExprAST*>(expr));
        case NodeKind::AllocExpr:
            return checkAllocExpr(static_cast<const AllocExprAST*>(expr));
        case NodeKind::FreeExpr:
            return checkFreeExpr(static_cast<const FreeExprAST*>(expr));
        case NodeKind::CastExpr:
            return checkCastExpr(static_cast<const CastExprAST*>(expr));
        case NodeKind::SizeofExpr:
            return checkSizeofExpr(static_cast<const SizeofExprAST*>(expr));
        default:
            return SemaType::Unknown();
    }
}

SemaType GrassSema::checkLiteralExpr(const LiteralExprAST* lit) {
    switch (lit->lit_kind) {
        case LiteralKind::Int: return SemaType::Int();
        case LiteralKind::Float: return SemaType::Float();
        case LiteralKind::String: return SemaType::String();
        case LiteralKind::Bool: return SemaType::Bool();
        case LiteralKind::Nil: return SemaType(SemaTypeKind::Pointer, "void", 1);
        case LiteralKind::Nullptr: return SemaType::Nullptr();
    }
    return SemaType::Unknown();
}

SemaType GrassSema::checkVariableExpr(const VariableExprAST* var) {
    if (var->name == "endl" || var->name == "std::endl") return SemaType::String();
    if (var->name == "BLACK" || var->name == "BLUE" || var->name == "GREEN" ||
        var->name == "CYAN" || var->name == "RED" || var->name == "MAGENTA" ||
        var->name == "BROWN" || var->name == "LIGHT_GRAY" || var->name == "DARK_GRAY" ||
        var->name == "LIGHT_BLUE" || var->name == "LIGHT_GREEN" || var->name == "LIGHT_CYAN" ||
        var->name == "LIGHT_RED" || var->name == "LIGHT_MAGENTA" || var->name == "YELLOW" ||
        var->name == "WHITE") {
        if (!current_scope_->lookupVariable(var->name)) {
            return SemaType::Int();
        }
    }
    if (var->name == "proc_mem") return SemaType::Int();

    size_t col_pos = var->name.rfind("::");
    if (col_pos != std::string::npos) {
        std::string prefix = var->name.substr(0, col_pos);
        std::string entry = var->name.substr(col_pos + 2);
        const EnumSymbol* es = findEnum(prefix);
        if (es) {
            if (es->values.count(entry)) {
                return SemaType::Int();
            }
            std::vector<std::string> enum_cands;
            for (const auto& kv : es->values) enum_cands.push_back(kv.first);
            reportError(var->span, "E210",
                        tr("в перечислении '" + prefix + "' отсутствует константа '" + entry + "'",
                           "Enum '" + prefix + "' has no enumerator named '" + entry + "'."),
                        hintWithTypo(entry, enum_cands,
                                     "Проверьте имя константы перечисления",
                                     "Check enum member name"));
            return SemaType::Int();
        }
    }

    VariableSymbol* sym = current_scope_->lookupVariable(var->name);
    if (!sym) {
        // Check if it's a field of 'this' (or inherited base class) when inside a method
        for (const StructSymbol* cur = current_struct_; cur != nullptr;
             cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
            auto fit = cur->fields.find(var->name);
            if (fit != cur->fields.end()) return fit->second;
        }
        // Check unscoped enums
        for (const auto& kv : enums_) {
            if (!kv.second.is_scoped && kv.second.values.count(var->name)) {
                return SemaType::Int();
            }
        }
        // Check if passing a function reference (e.g. thread(fn, ...), attach_sound(fn, ...))
        if (functions_.count(var->name)) {
            return SemaType::Ptr(SemaType::Void());
        }
        reportError(var->span, "E201",
                    tr("необъявленная переменная '" + var->name + "'",
                       "Undeclared variable '" + var->name + "'."),
                    hintWithTypo(var->name, collectVisibleVarCandidates(),
                                 "Объявите переменную перед использованием",
                                 "Declare variable with type before using it"));
        return SemaType::Unknown();
    }
    return sym->type;
}

SemaType GrassSema::checkBinaryExpr(const BinaryExprAST* bin) {
    if (!bin) return SemaType::Unknown();
    SemaType lhs = checkExpr(bin->lhs.get());
    SemaType rhs = checkExpr(bin->rhs.get());

    switch (bin->op) {
        case TOK_PLUS:
            if (lhs.is_pointer() && rhs.is_integral()) return lhs;
            if (rhs.is_pointer() && lhs.is_integral()) return rhs;
            if (lhs.kind == SemaTypeKind::Int && rhs.kind == SemaTypeKind::Int) return SemaType::Int();
            if (lhs.is_string() || rhs.is_string()) return SemaType::String();
            if (lhs.is_numeric() && rhs.is_numeric()) {
                if (lhs.kind == SemaTypeKind::Float || rhs.kind == SemaTypeKind::Float) return SemaType::Float();
                return SemaType::Int();
            }
            if (lhs.is_any() || rhs.is_any() || (!strict_mode_ && (lhs.is_unknown() || rhs.is_unknown()))) return SemaType::Any();
            reportError(bin->span, "E204",
                        tr("недопустимые операнды для бинарного оператора '+': '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                           "Invalid operands to binary operator '+': '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                        tr("Операнды должны быть числовыми или строками для конкатенации",
                           "Operands must be numeric or strings for concatenation"));
            return SemaType::Unknown();

        case TOK_MINUS:
            if (lhs.is_pointer() && rhs.is_integral()) return lhs;
            if (lhs.is_pointer() && rhs.is_pointer()) {
                if (strict_mode_ && !lhs.equals(rhs) && lhs.name != "void" && rhs.name != "void") {
                    reportError(bin->span, "E204",
                                tr("нельзя вычитать указатели разных типов: '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                                   "Cannot subtract pointers of different types: '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                                tr("Приведите указатели к совместимому типу", "Cast pointers to compatible types"));
                }
                return SemaType::Int();
            }
            if (lhs.kind == SemaTypeKind::Int && rhs.kind == SemaTypeKind::Int) return SemaType::Int();
            if (lhs.is_numeric() && rhs.is_numeric()) {
                if (lhs.kind == SemaTypeKind::Float || rhs.kind == SemaTypeKind::Float) return SemaType::Float();
                return SemaType::Int();
            }
            if (lhs.is_any() || rhs.is_any() || (!strict_mode_ && (lhs.is_unknown() || rhs.is_unknown()))) return SemaType::Any();
            reportError(bin->span, "E204",
                        tr("недопустимые операнды для бинарного оператора '-': '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                           "Invalid operands to binary operator '-': '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                        tr("Операнды арифметических операций должны быть числовыми",
                           "Operands of arithmetic operations must be numeric"));
            return SemaType::Unknown();

        case TOK_STAR:
        case TOK_SLASH:
        case TOK_MOD:
            if (strict_mode_ && (lhs.is_pointer() || rhs.is_pointer())) {
                reportError(bin->span, "E204",
                            tr("нельзя выполнять умножение или деление с указателями: '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                               "Cannot perform multiplication/division on pointer types: '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                            tr("Используйте числовые значения вместо указателей", "Use numeric values instead of pointers"));
                return SemaType::Unknown();
            }
            if (lhs.kind == SemaTypeKind::Int && rhs.kind == SemaTypeKind::Int) return SemaType::Int();
            if (lhs.is_numeric() && rhs.is_numeric()) {
                if (bin->op == TOK_MOD) return SemaType::Int();
                if (lhs.kind == SemaTypeKind::Float || rhs.kind == SemaTypeKind::Float) return SemaType::Float();
                return SemaType::Int();
            }
            if (lhs.is_any() || rhs.is_any() || (!strict_mode_ && (lhs.is_unknown() || rhs.is_unknown()))) return SemaType::Any();
            reportError(bin->span, "E204",
                        tr("недопустимые операнды для бинарного оператора '" + bin->op_str + "': '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                           "Invalid operands to binary operator '" + bin->op_str + "': '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                        tr("Операнды арифметических операций должны быть числовыми",
                           "Operands of arithmetic operations must be numeric"));
            return SemaType::Unknown();

        case TOK_AMP:
        case TOK_PIPE:
        case TOK_CARET:
        case TOK_SHL:
        case TOK_SHR:
            if ((!lhs.is_integral() && !lhs.is_any() && !lhs.is_unknown()) ||
                (!rhs.is_integral() && !rhs.is_any() && !rhs.is_unknown())) {
                reportError(bin->span, "E204",
                            tr("побитовый оператор '" + bin->op_str + "' требует целочисленные операнды, получены '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                               "Bitwise operator '" + bin->op_str + "' requires integral operands, but got '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                            tr("Побитовые операции допустимы только для целых чисел",
                               "Bitwise operations are only valid on integer types"));
                return SemaType::Unknown();
            }
            return SemaType::Int();

        case TOK_LT:
        case TOK_GT:
        case TOK_LTE:
        case TOK_GTE:
            if (lhs.is_pointer() && rhs.is_pointer()) {
                return SemaType::Bool();
            }
            if ((!lhs.is_numeric() && !lhs.is_any() && !lhs.is_unknown()) ||
                (!rhs.is_numeric() && !rhs.is_any() && !rhs.is_unknown())) {
                reportError(bin->span, "E204",
                            tr("оператор сравнения '" + bin->op_str + "' требует числовые или указательные операнды, получены '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                               "Comparison operator '" + bin->op_str + "' requires numeric or pointer operands, but got '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                            tr("Сравнивайте числовые выражения или указатели",
                               "Compare numeric or pointer expressions"));
            }
            return SemaType::Bool();

        case TOK_EQ:
        case TOK_NEQ:
            if (lhs.is_pointer() && rhs.is_pointer()) {
                return SemaType::Bool();
            }
            if ((lhs.is_pointer() && rhs.is_integral()) || (rhs.is_pointer() && lhs.is_integral())) {
                return SemaType::Bool();
            }
            if (strict_mode_ && (lhs.is_pointer() != rhs.is_pointer())) {
                reportError(bin->span, "E204",
                            tr("нельзя сравнивать указатель и не-указатель: '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                               "Cannot compare pointer and non-pointer types '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                            tr("Приведите типы к одному виду перед сравнением",
                               "Cast or compare matching types"));
                return SemaType::Bool();
            }
            if (!lhs.is_assignable_to(rhs, strict_mode_) && !rhs.is_assignable_to(lhs, strict_mode_)) {
                reportError(bin->span, "E204",
                            tr("нельзя сравнивать несовместимые типы '" + lhs.toString() + "' и '" + rhs.toString() + "'",
                               "Cannot compare incompatible types '" + lhs.toString() + "' and '" + rhs.toString() + "'."),
                            tr("Операнды '==' и '!=' должны иметь совместимые типы",
                               "Operands of '==' and '!=' must have matching types"));
            }
            return SemaType::Bool();

        case TOK_AND:
        case TOK_OR:
            return SemaType::Bool();

        default:
            return SemaType::Unknown();
    }
}

SemaType GrassSema::checkUnaryExpr(const UnaryExprAST* un) {
    if (!un) return SemaType::Unknown();
    SemaType operand_type = checkExpr(un->operand.get());

    switch (un->op) {
        case TOK_MINUS:
            if (!operand_type.is_numeric() && !operand_type.is_any() && !operand_type.is_unknown()) {
                reportError(un->span, "E204",
                            tr("унарный оператор '-' требует числовой операнд, получен '" + operand_type.toString() + "'",
                               "Unary '-' requires numeric operand, got '" + operand_type.toString() + "'."),
                            tr("Применяйте унарный '-' только к числам",
                               "Apply unary '-' only to numbers"));
                return SemaType::Unknown();
            }
            return operand_type;

        case TOK_NOT:
            return SemaType::Bool();

        case TOK_TILDE:
            if (!operand_type.is_integral() && !operand_type.is_any() && !operand_type.is_unknown()) {
                reportError(un->span, "E204",
                            tr("побитовое НЕ '~' требует целочисленный операнд, получен '" + operand_type.toString() + "'",
                               "Bitwise not '~' requires integral operand, got '" + operand_type.toString() + "'."),
                            tr("Применяйте '~' только к целым числам",
                               "Apply bitwise '~' only to integers"));
                return SemaType::Unknown();
            }
            return SemaType::Int();

        case TOK_STAR: // Dereference *ptr
            if (!operand_type.is_pointer() && !operand_type.is_any() && !operand_type.is_unknown()) {
                reportError(un->span, "E212",
                            tr("нельзя разыменовать тип '" + operand_type.toString() + "', не являющийся указателем",
                               "Cannot dereference non-pointer type '" + operand_type.toString() + "'."),
                            tr("Операнд унарного '*' должен быть указателем",
                               "Operand of unary '*' must be a pointer"));
                return SemaType::Unknown();
            }
            if (operand_type.is_pointer() && operand_type.element_type) {
                return *operand_type.element_type;
            }
            return SemaType::Int();

        case TOK_AMP: // Address-of &var
            if (un->operand &&
                un->operand->node_kind != NodeKind::VariableExpr &&
                un->operand->node_kind != NodeKind::MemberAccessExpr &&
                un->operand->node_kind != NodeKind::IndexExpr) {
                reportError(un->span, "E212",
                            tr("нельзя взять адрес выражения, не являющегося lvalue",
                               "Cannot take address of non-lvalue expression."),
                            tr("Операндом '&' должна быть переменная, поле или элемент массива",
                               "Operand of unary '&' must be an lvalue"));
                return SemaType::Unknown();
            }
            return SemaType::Ptr(operand_type);

        case TOK_INC:
        case TOK_DEC:
            if (!operand_type.is_numeric() && !operand_type.is_pointer() && !operand_type.is_any() && !operand_type.is_unknown()) {
                reportError(un->span, "E204",
                            tr("инкремент/декремент требует числовой тип или указатель",
                               "Increment/decrement requires numeric or pointer operand."),
                            tr("Применяйте '++'/'--' только к числам и указателям",
                               "Apply '++'/'--' to numeric variable"));
                return SemaType::Unknown();
            }
            return operand_type;

        default:
            return operand_type;
    }
}

SemaType GrassSema::checkPostfixExpr(const PostfixExprAST* post) {
    SemaType operand_type = checkExpr(post->operand.get());
    if (!operand_type.is_numeric() && !operand_type.is_pointer() && !operand_type.is_any() && !operand_type.is_unknown()) {
        reportError(post->span, "E204",
                    tr("постфиксный оператор '" + post->op_str + "' требует числовой тип или указатель",
                       "Postfix operator requires numeric or pointer operand."),
                    tr("Применяйте '++'/'--' к числовой переменной или указателю",
                       "Apply '++'/'--' to numeric variable"));
        return SemaType::Unknown();
    }
    return operand_type;
}

SemaType GrassSema::checkCallExpr(const CallExprAST* call) {
    auto is_vdpp_25d_3d_func = [](const std::string& n) {
        return n == "__vdpp_require_25d_3d__" ||
               n == "obj_pos" || n == "obj_rot" || n == "obj_scale" ||
               n == "obj_color" || n == "obj_visible" ||
               n == "cam_pos" || n == "cam_look" || n == "cam_fov" ||
               n == "light_pos" || n == "light_color" || n == "raycast_hit";
    };
    if (is_vdpp_25d_3d_func(call->callee)) {
        if (!uses_vdpp_) {
            reportError(call->span, "E217",
                        tr("2.5D и 3D графика доступна только в библиотеке !vd++!",
                           "2.5D and 3D graphics are only available with !vd++!"),
                        tr("Подключите !vd++! в начале программы",
                           "Include !vd++! at the start of the program"));
        }
        if (call->callee == "__vdpp_require_25d_3d__") {
            return SemaType::Void();
        }
    }

    // Check alloc and free builtins called via call expression
    if (call->callee == "alloc") {
        if (call->args.size() != 1) {
            reportError(call->span, "E206",
                        tr("функция 'alloc' ожидает 1 аргумент, передано " + std::to_string(call->args.size()),
                           "Function 'alloc' expects 1 argument, but " + std::to_string(call->args.size()) + " were provided."),
                        tr("Передайте размер выделяемой памяти в байтах",
                           "Pass size in bytes to alloc()"));
        } else {
            SemaType sz_type = checkExpr(call->args[0].get());
            if (!sz_type.is_integral() && !sz_type.is_any() && !sz_type.is_unknown()) {
                reportError(call->args[0]->span, "E207",
                            tr("аргумент функции 'alloc()' должен быть целым числом, получен '" + sz_type.toString() + "'",
                               "Argument to 'alloc()' must be an integer, got '" + sz_type.toString() + "'."),
                            tr("Передайте размер в байтах как целое число",
                               "Pass size in bytes as an integer"));
            }
        }
        return SemaType::Ptr(SemaType::Void());
    }

    if (call->callee == "free") {
        if (call->args.size() != 1) {
            reportError(call->span, "E206",
                        tr("функция 'free' ожидает 1 аргумент, передано " + std::to_string(call->args.size()),
                           "Function 'free' expects 1 argument, but " + std::to_string(call->args.size()) + " were provided."),
                        tr("Передайте указатель в free()",
                           "Pass pointer to free()"));
        } else {
            SemaType tgt_type = checkExpr(call->args[0].get());
            if (!tgt_type.is_pointer() && !tgt_type.is_any() && !tgt_type.is_unknown()) {
                reportError(call->args[0]->span, "E212",
                            tr("аргумент функции 'free()' должен быть указателем, получен '" + tgt_type.toString() + "'",
                               "Argument to 'free()' must be a pointer, got '" + tgt_type.toString() + "'."),
                            tr("Передайте указатель, ранее выделенный через alloc()",
                               "Pass a pointer previously allocated with alloc()"));
            }
        }
        return SemaType::Void();
    }

    const FunctionSymbol* func = findFunction(call->callee);
    if (!func && current_struct_) {
        for (const StructSymbol* cur = current_struct_; cur != nullptr;
             cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
            auto mit = cur->methods.find(call->callee);
            if (mit != cur->methods.end()) {
                func = &mit->second;
                break;
            }
        }
    }
    if (!func) {
        // Check if it's a struct/class constructor call: Token(...)
        const StructSymbol* st_ctor = findStruct(call->callee);
        if (st_ctor) {
            if (!st_ctor->constructors.empty()) {
                const FunctionSymbol* matched = nullptr;
                for (const auto& cs : st_ctor->constructors) {
                    if (cs.params.size() == call->args.size()) {
                        matched = &cs;
                        break;
                    }
                }
                if (!matched) {
                    reportError(call->span, "E206",
                                tr("нет подходящего конструктора для '" + call->callee + "' с " + std::to_string(call->args.size()) + " аргументами",
                                   "No matching constructor for '" + call->callee + "' taking " +
                                   std::to_string(call->args.size()) + " arguments."),
                                tr("Проверьте количество аргументов конструктора",
                                   "Match constructor parameter count"));
                } else {
                    for (size_t i = 0; i < call->args.size(); ++i) {
                        SemaType arg_t = checkExpr(call->args[i].get());
                        if (!arg_t.is_assignable_to(matched->params[i].second, strict_mode_)) {
                            reportError(call->args[i]->span, "E207",
                                        tr("аргумент " + std::to_string(i + 1) + " конструктора '" + call->callee +
                                           "' ожидал тип '" + matched->params[i].second.toString() + "', но получен '" + arg_t.toString() + "'",
                                           "Constructor argument " + std::to_string(i + 1) + " of '" + call->callee +
                                           "' expected '" + matched->params[i].second.toString() + "', got '" + arg_t.toString() + "'."),
                                        tr("Приведите аргумент к ожидаемому типу", "Ensure argument type matches parameter type"));
                        }
                    }
                    return SemaType::CustomStruct(st_ctor->name);
                }
            } else {
                for (const auto& a : call->args) checkExpr(a.get());
            }
            return SemaType::CustomStruct(st_ctor->name);
        } else if (size_t col = call->callee.rfind("::"); col != std::string::npos) {
            std::string cls_part = call->callee.substr(0, col);
            std::string meth_part = call->callee.substr(col + 2);
            if (const StructSymbol* st = findStruct(cls_part)) {
                auto mit = st->methods.find(meth_part);
                if (mit != st->methods.end()) {
                    func = &mit->second;
                }
            }
        }
        if (!func) {
            reportError(call->span, "E205",
                        tr("вызов необъявленной функции '" + call->callee + "'",
                           "Call to undeclared function '" + call->callee + "'."),
                        hintWithTypo(call->callee, collectCallableCandidates(),
                                     "Проверьте написание имени или объявите функцию до вызова",
                                     "Check spelling or declare function before calling"));
            return SemaType::Unknown();
        }
    }

    // Argument count check
    bool flex_thread_arity = ((call->callee == "thread_join" || call->callee == "mutex_lock") &&
                              (call->args.size() >= 1 && call->args.size() <= 2)) ||
                             (call->callee == "net_close" && call->args.size() <= 1);
    if (func->is_extern_c && func->is_variadic) {
        if (call->args.size() < func->params.size()) {
            reportError(call->span, "E206",
                        tr("функция '" + call->callee + "' ожидает минимум " + std::to_string(func->params.size()) +
                           " арг., но передано " + std::to_string(call->args.size()),
                           "Variadic function '" + call->callee + "' expects at least " + std::to_string(func->params.size()) +
                           " arguments, but " + std::to_string(call->args.size()) + " were provided."),
                        tr("Передайте все обязательные аргументы функции",
                           "Provide all required arguments"));
        }
    } else if (!func->is_variadic && !flex_thread_arity && call->args.size() != func->params.size()) {
        reportError(call->span, "E206",
                    tr("функция '" + call->callee + "' ожидает " + std::to_string(func->params.size()) +
                       " арг., но передано " + std::to_string(call->args.size()),
                       "Function '" + call->callee + "' expects " + std::to_string(func->params.size()) +
                       " arguments, but " + std::to_string(call->args.size()) + " were provided."),
                    tr("Проверьте количество аргументов в соответствии с объявлением функции",
                       "Ensure argument count matches function declaration"));
    }

    // Argument type check
    size_t count = std::min(call->args.size(), func->params.size());
    for (size_t i = 0; i < count; ++i) {
        SemaType arg_type = checkExpr(call->args[i].get());
        const SemaType& param_type = func->params[i].second;
        if (arg_type.is_vec() && !param_type.is_pointer()) {
            reportError(call->args[i]->span, "E215",
                        tr("нельзя передавать '" + arg_type.toString() + "' по значению в функцию '" + call->callee +
                           "' (поверхностное копирование запрещено во избежание двойного освобождения памяти)",
                           "Cannot pass '" + arg_type.toString() + "' by value to function '" + call->callee + "' (implicit shallow copy is forbidden to prevent double-free)."),
                        tr("Передайте указатель через '&' и объявите параметр как '" + arg_type.toString() + "*'",
                           "Pass a pointer using '&' and declare parameter as '" + arg_type.toString() + "*'"));
        } else if (!arg_type.is_assignable_to(param_type, strict_mode_)) {
            reportError(call->args[i]->span, "E207",
                        tr("аргумент " + std::to_string(i + 1) + " функции '" + call->callee + "' ожидал тип '" +
                           param_type.toString() + "', но получен '" + arg_type.toString() + "'",
                           "Argument " + std::to_string(i + 1) + " of function '" + call->callee + "' expected type '" +
                           param_type.toString() + "', but got '" + arg_type.toString() + "'."),
                        tr("Убедитесь, что тип аргумента совпадает с типом параметра",
                           "Ensure argument type matches expected parameter type"));
        }
    }
    for (size_t i = count; i < call->args.size(); ++i) {
        SemaType varg_type = checkExpr(call->args[i].get());
        if (func->is_extern_c) {
            std::string v_ru, v_en;
            if (!isCABICompatibleType(varg_type, false, v_ru, v_en)) {
                reportError(call->args[i]->span, "E220",
                            "Несовместимость с C-ABI в вариативном аргументе " + std::to_string(i + 1) +
                            " вызова extern \"C\" '" + call->callee + "': " + v_ru,
                            "Передайте C-совместимое значение в extern \"C\" функцию");
            }
        }
    }

    return func->return_type;
}

SemaType GrassSema::checkMemberAccessExpr(const MemberAccessExprAST* mem) {
    if (!mem || !mem->object) return SemaType::Unknown();
    if (!mem->is_arrow && mem->is_method_call && mem->object->node_kind == NodeKind::VariableExpr) {
        auto vobj = static_cast<const VariableExprAST*>(mem->object.get());
        if (vobj->name == "display" && !(current_scope_ && current_scope_->lookupVariable("display"))) {
            std::string ns_fn = "display." + mem->member;
            const FunctionSymbol* func = findFunction(ns_fn);
            if (!func) {
                std::vector<std::string> disp_cands = {
                    "init", "attach", "width", "height", "rgb", "rgba",
                    "clear", "pixel", "get_pixel", "rect", "box", "line",
                    "text", "blit", "grab", "copy", "show", "show_rect",
                    "open", "close"
                };
                reportError(mem->span, "E210",
                            tr("в библиотеке !display! нет функции 'display." + mem->member + "'",
                               "Display namespace has no function named 'display." + mem->member + "'."),
                            hintWithTypo(mem->member, disp_cands,
                                         "Проверьте имя функции display.*",
                                         "Check display.* function name"));
                return SemaType::Unknown();
            }
            if (mem->method_args.size() != func->params.size()) {
                reportError(mem->span, "E206",
                            tr("функция 'display." + mem->member + "' ожидает " + std::to_string(func->params.size()) +
                               " арг., но передано " + std::to_string(mem->method_args.size()),
                               "Function 'display." + mem->member + "' expects " + std::to_string(func->params.size()) +
                               " arguments, but " + std::to_string(mem->method_args.size()) + " were provided."),
                            tr("Проверьте количество аргументов вызова",
                               "Ensure argument count matches function declaration"));
            }
            size_t count = std::min(mem->method_args.size(), func->params.size());
            for (size_t i = 0; i < count; ++i) {
                SemaType arg_type = checkExpr(mem->method_args[i].get());
                const SemaType& param_type = func->params[i].second;
                if (!arg_type.is_assignable_to(param_type, strict_mode_)) {
                    reportError(mem->method_args[i]->span, "E207",
                                tr("аргумент " + std::to_string(i + 1) + " функции 'display." + mem->member + "' ожидал тип '" +
                                   param_type.toString() + "', но получен '" + arg_type.toString() + "'",
                                   "Argument " + std::to_string(i + 1) + " of 'display." + mem->member + "' expected type '" +
                                   param_type.toString() + "', but got '" + arg_type.toString() + "'."),
                                tr("Приведите аргумент к типу параметра",
                                   "Ensure argument type matches expected parameter type"));
                }
            }
            return func->return_type;
        }
    }
    if (!mem->is_arrow && !mem->is_method_call && mem->object->node_kind == NodeKind::VariableExpr) {
        auto vobj = static_cast<const VariableExprAST*>(mem->object.get());
        if (const EnumSymbol* es = findEnum(vobj->name)) {
            if (es->values.count(mem->member)) {
                return SemaType::Int();
            }
            std::vector<std::string> enum_cands;
            for (const auto& kv : es->values) enum_cands.push_back(kv.first);
            reportError(mem->span, "E210",
                        tr("в перечислении '" + vobj->name + "' нет константы '" + mem->member + "'",
                           "Enum '" + vobj->name + "' has no enumerator named '" + mem->member + "'."),
                        hintWithTypo(mem->member, enum_cands,
                                     "Проверьте имя константы перечисления",
                                     "Check enum constant name"));
            return SemaType::Int();
        }
    }
    SemaType obj_type = checkExpr(mem->object.get());
    bool is_this_ptr = (mem->object->node_kind == NodeKind::VariableExpr &&
                        static_cast<const VariableExprAST*>(mem->object.get())->name == "this");

    if (mem->is_arrow) {
        if (!obj_type.is_pointer()) {
            reportError(mem->span, "E212",
                        tr("оператор '->' требует указатель, но получен тип '" + obj_type.toString() + "'",
                           "Operator '->' requires a pointer type, got '" + obj_type.toString() + "'."),
                        tr("Используйте '.' для значений или возьмите адрес с помощью '&'",
                           "Use '.' for value types or take address with '&'"));
            return SemaType::Unknown();
        }
        if (obj_type.element_type) {
            obj_type = *obj_type.element_type;
        } else {
            obj_type = SemaType::Any();
        }
    } else {
        if (obj_type.is_pointer()) {
            if (strict_mode_ && !is_this_ptr) {
                reportError(mem->span, "E212",
                            tr("нельзя использовать '.' для типа-указателя '" + obj_type.toString() + "'",
                               "Cannot use '.' on pointer type '" + obj_type.toString() + "'."),
                            tr("Используйте '->' для обращения к членам по указателю",
                               "Use '->' for pointer member access"));
                return SemaType::Unknown();
            } else if (obj_type.element_type) {
                obj_type = *obj_type.element_type;
            }
        }
    }

    // Built-in array methods: push, pop, len, size, clear
    if (obj_type.kind == SemaTypeKind::Array) {
        if (mem->is_method_call) {
            if (mem->member == "push") {
                for (const auto& arg : mem->method_args) {
                    checkExpr(arg.get());
                }
                return SemaType::Void();
            } else if (mem->member == "pop") {
                return obj_type.element_type ? *obj_type.element_type : SemaType::Int();
            } else if (mem->member == "len" || mem->member == "size") {
                return SemaType::Int();
            } else if (mem->member == "clear") {
                return SemaType::Void();
            }
        }
        reportError(mem->span, "E210",
                    tr("обращение к члену '" + mem->member + "' для типа массива не поддерживается",
                       "Member access '" + mem->member + "' on array type is not supported."),
                    hintWithTypo(mem->member, {"push", "pop", "len", "size", "clear"},
                                 "Используйте .push(), .pop(), .len(), .size() или .clear()",
                                 "Use .push(), .pop(), or .len()"));
        return SemaType::Unknown();
    }

    // Built-in vec<T> / vector<T> methods
    if (obj_type.kind == SemaTypeKind::Vec) {
        SemaType elem_t = obj_type.element_type ? *obj_type.element_type : SemaType::Any();
        if (!mem->is_method_call) {
            reportError(mem->span, "E210",
                        tr("прямой доступ к полю '" + mem->member + "' у '" + obj_type.toString() + "' не поддерживается",
                           "Direct field access '" + mem->member + "' on '" + obj_type.toString() + "' is not supported."),
                        tr("Используйте методы .size(), .capacity(), .empty(), .data(), .push(), .pop(), .clear(), .reserve()",
                           "Use methods .size(), .capacity(), .empty(), .data(), .push(), .pop(), .clear(), .reserve()"));
            return SemaType::Unknown();
        }
        const std::string& m = mem->member;
        if (m == "push" || m == "push_back") {
            if (mem->method_args.size() != 1) {
                reportError(mem->span, "E206",
                            tr("метод '" + m + "' у '" + obj_type.toString() + "' ожидает 1 аргумент",
                               "Method '" + m + "' on '" + obj_type.toString() + "' expects 1 argument."),
                            tr("Передайте элемент типа '" + elem_t.toString() + "'",
                               "Pass element of type '" + elem_t.toString() + "'"));
                return SemaType::Void();
            }
            SemaType arg_t = checkExpr(mem->method_args[0].get());
            if (arg_t.is_vec()) {
                reportError(mem->method_args[0]->span, "E215",
                            tr("нельзя поместить '" + arg_t.toString() + "' в вектор поверхностным копированием",
                               "Cannot shallow-copy push '" + arg_t.toString() + "' into vector."),
                            tr("Храните указатели или структуры", "Store pointers or structs"));
            } else if (!arg_t.is_assignable_to(elem_t, strict_mode_)) {
                reportError(mem->method_args[0]->span, "E207",
                            tr("аргумент 1 метода '" + m + "' ожидал тип '" + elem_t.toString() + "', но получен '" + arg_t.toString() + "'",
                               "Argument 1 of '" + m + "' expected type '" + elem_t.toString() + "', but got '" + arg_t.toString() + "'."),
                            tr("Значение должно соответствовать типу элементов вектора",
                               "Ensure pushed value matches element type"));
            }
            return SemaType::Void();
        }
        if (m == "pop" || m == "pop_back" || m == "clear") {
            if (!mem->method_args.empty()) {
                reportError(mem->span, "E206",
                            tr("метод '" + m + "' не принимает аргументов",
                               "Method '" + m + "' expects 0 arguments."),
                            tr("Удалите лишние аргументы", "Remove arguments"));
            }
            return SemaType::Void();
        }
        if (m == "size" || m == "capacity") {
            if (!mem->method_args.empty()) {
                reportError(mem->span, "E206",
                            tr("метод '" + m + "' не принимает аргументов",
                               "Method '" + m + "' expects 0 arguments."),
                            tr("Удалите лишние аргументы", "Remove arguments"));
            }
            return SemaType::Int();
        }
        if (m == "empty") {
            if (!mem->method_args.empty()) {
                reportError(mem->span, "E206",
                            tr("метод 'empty' не принимает аргументов",
                               "Method 'empty' expects 0 arguments."),
                            tr("Удалите лишние аргументы", "Remove arguments"));
            }
            return SemaType::Bool();
        }
        if (m == "reserve") {
            if (mem->method_args.size() != 1) {
                reportError(mem->span, "E206",
                            tr("метод 'reserve' ожидает 1 целочисленный аргумент",
                               "Method 'reserve' expects 1 integer argument."),
                            tr("Передайте новую ёмкость", "Pass new capacity"));
                return SemaType::Void();
            }
            SemaType arg_t = checkExpr(mem->method_args[0].get());
            if (!arg_t.is_integral() && !arg_t.is_any() && !arg_t.is_unknown()) {
                reportError(mem->method_args[0]->span, "E207",
                            tr("аргумент метода 'reserve' должен быть целым числом, получен '" + arg_t.toString() + "'",
                               "Argument to 'reserve' must be an integer, got '" + arg_t.toString() + "'."),
                            tr("Передайте целое число", "Pass integer capacity"));
            }
            return SemaType::Void();
        }
        if (m == "data") {
            if (!mem->method_args.empty()) {
                reportError(mem->span, "E206",
                            tr("метод 'data' не принимает аргументов",
                               "Method 'data' expects 0 arguments."),
                            tr("Удалите лишние аргументы", "Remove arguments"));
            }
            return SemaType::Ptr(elem_t);
        }
        reportError(mem->span, "E210",
                    tr("у '" + obj_type.toString() + "' нет метода '" + m + "'",
                       "'" + obj_type.toString() + "' has no method named '" + m + "'."),
                    hintWithTypo(m, {"push", "push_back", "pop", "pop_back", "size", "capacity", "empty", "clear", "reserve", "data"},
                                 "Доступные методы: push, push_back, pop, pop_back, size, capacity, empty, clear, reserve, data",
                                 "Available methods: push, push_back, pop, pop_back, size, capacity, empty, clear, reserve, data"));
        return SemaType::Unknown();
    }

    if (!obj_type.is_struct() && !obj_type.is_any() && !obj_type.is_unknown()) {
        reportError(mem->span, "E210",
                    tr("доступ к члену '" + mem->member + "' у неструктурного типа '" + obj_type.toString() + "'",
                       "Member access '" + mem->member + "' on non-struct type '" + obj_type.toString() + "'."),
                    tr("Члены (поля и методы) есть только у структур и классов",
                       "Only struct and class objects have members"));
        return SemaType::Unknown();
    }

    if (obj_type.is_any() || obj_type.is_unknown()) return SemaType::Any();

    const StructSymbol* st = findStruct(obj_type.name);
    if (!st) {
        std::vector<std::string> st_cands;
        for (const auto& kv : structs_) st_cands.push_back(kv.first);
        reportError(mem->span, "E210",
                    tr("неизвестная структура '" + obj_type.name + "'",
                       "Undefined struct '" + obj_type.name + "'."),
                    hintWithTypo(obj_type.name, st_cands,
                                 "Объявите структуру перед использованием",
                                 "Declare struct before using it"));
        return SemaType::Unknown();
    }

    std::unordered_set<std::string> visited_fields;
    std::unordered_set<std::string> visited_methods;

    auto is_derived_or_same = [this](const std::string& derived_name, const std::string& owner_name) -> bool {
        const StructSymbol* cur = findStruct(derived_name);
        std::unordered_set<std::string> seen;
        while (cur && !seen.count(cur->name)) {
            if (cur->name == owner_name) return true;
            seen.insert(cur->name);
            cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class);
        }
        return false;
    };

    if (mem->is_method_call) {
        std::string owner_name;
        const FunctionSymbol* method = nullptr;
        {
            const StructSymbol* cur = st;
            while (cur && !visited_methods.count(cur->name)) {
                visited_methods.insert(cur->name);
                auto mit = cur->methods.find(mem->member);
                if (mit != cur->methods.end()) {
                    method = &mit->second;
                    owner_name = cur->name;
                    break;
                }
                cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class);
            }
        }
        if (!method) {
            reportError(mem->span, "E210",
                        tr("в структуре/классе '" + obj_type.name + "' отсутствует метод '" + mem->member + "'",
                           "Struct/Class '" + obj_type.name + "' has no method named '" + mem->member + "'."),
                        hintWithTypo(mem->member, collectStructMethodCandidates(st),
                                     "Проверьте имя метода или объявите его в структуре",
                                     "Check method name or declare method in struct"));
            return SemaType::Unknown();
        }
        if (const StructSymbol* owner_st = findStruct(owner_name)) {
            auto acc_it = owner_st->method_access.find(mem->member);
            if (acc_it != owner_st->method_access.end()) {
                if (acc_it->second == AccessLevel::Private && (!current_struct_ || current_struct_->name != owner_st->name)) {
                    reportError(mem->span, "E211",
                                tr("метод '" + mem->member + "' класса '" + owner_st->name + "' является приватным (private)",
                                   "Method '" + mem->member + "' of '" + owner_st->name + "' is private."),
                                tr("Сделайте метод public или вызывайте его внутри того же класса",
                                   "Make method public or call it from within the same class"));
                } else if (acc_it->second == AccessLevel::Protected &&
                           (!current_struct_ || !is_derived_or_same(current_struct_->name, owner_st->name))) {
                    reportError(mem->span, "E211",
                                tr("метод '" + mem->member + "' класса '" + owner_st->name + "' защищён (protected)",
                                   "Method '" + mem->member + "' of '" + owner_st->name + "' is protected."),
                                tr("Доступ к protected-методам разрешён только внутри класса и его наследников",
                                   "Protected methods are only accessible within the class and its subclasses"));
                }
            }
        }

        if (mem->method_args.size() != method->params.size()) {
            reportError(mem->span, "E206",
                        tr("метод '" + mem->member + "' ожидает " + std::to_string(method->params.size()) +
                           " арг., но передано " + std::to_string(mem->method_args.size()),
                           "Method '" + mem->member + "' expects " + std::to_string(method->params.size()) +
                           " arguments, but " + std::to_string(mem->method_args.size()) + " were provided."),
                        tr("Проверьте количество аргументов метода",
                           "Ensure argument count matches method declaration"));
        }

        size_t count = std::min(mem->method_args.size(), method->params.size());
        for (size_t i = 0; i < count; ++i) {
            SemaType arg_type = checkExpr(mem->method_args[i].get());
            const SemaType& param_type = method->params[i].second;
            if (!arg_type.is_assignable_to(param_type, strict_mode_)) {
                reportError(mem->method_args[i]->span, "E207",
                            tr("аргумент " + std::to_string(i + 1) + " метода '" + mem->member + "' ожидал тип '" +
                               param_type.toString() + "', но получен '" + arg_type.toString() + "'",
                               "Argument " + std::to_string(i + 1) + " of method '" + mem->member + "' expected type '" +
                               param_type.toString() + "', but got '" + arg_type.toString() + "'."),
                            tr("Приведите аргумент к типу параметра",
                               "Ensure argument type matches expected parameter type"));
            }
        }

        return method->return_type;
    } else {
        std::string owner_name;
        const SemaType* ftype = nullptr;
        {
            const StructSymbol* cur = st;
            while (cur && !visited_fields.count(cur->name)) {
                visited_fields.insert(cur->name);
                auto fit = cur->fields.find(mem->member);
                if (fit != cur->fields.end()) {
                    ftype = &fit->second;
                    owner_name = cur->name;
                    break;
                }
                cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class);
            }
        }
        if (!ftype) {
            reportError(mem->span, "E210",
                        tr("в структуре '" + obj_type.name + "' отсутствует поле '" + mem->member + "'",
                           "Struct '" + obj_type.name + "' has no field named '" + mem->member + "'."),
                        hintWithTypo(mem->member, collectStructFieldCandidates(st),
                                     "Проверьте объявление структуры для списка доступных полей",
                                     "Check struct declaration for available fields"));
            return SemaType::Unknown();
        }
        if (const StructSymbol* owner_st = findStruct(owner_name)) {
            auto acc_it = owner_st->field_access.find(mem->member);
            if (acc_it != owner_st->field_access.end()) {
                if (acc_it->second == AccessLevel::Private && (!current_struct_ || current_struct_->name != owner_st->name)) {
                    reportError(mem->span, "E211",
                                tr("поле '" + mem->member + "' класса '" + owner_st->name + "' является приватным (private)",
                                   "Field '" + mem->member + "' of '" + owner_st->name + "' is private."),
                                tr("Сделайте поле public или используйте геттер/сеттер",
                                   "Make field public or use an accessor method"));
                } else if (acc_it->second == AccessLevel::Protected &&
                           (!current_struct_ || !is_derived_or_same(current_struct_->name, owner_st->name))) {
                    reportError(mem->span, "E211",
                                tr("поле '" + mem->member + "' класса '" + owner_st->name + "' защищено (protected)",
                                   "Field '" + mem->member + "' of '" + owner_st->name + "' is protected."),
                                tr("Доступ к protected-полям разрешён только внутри класса и его наследников",
                                   "Protected fields are only accessible within the class and its subclasses"));
                }
            }
        }
        return *ftype;
    }
}

SemaType GrassSema::checkIndexExpr(const IndexExprAST* idx) {
    if (!idx) return SemaType::Unknown();
    SemaType target_type = checkExpr(idx->target.get());
    SemaType idx_type = checkExpr(idx->index.get());

    if (!idx_type.is_integral() && !idx_type.is_any() && !idx_type.is_unknown()) {
        reportError(idx->index ? idx->index->span : idx->span, "E203",
                    tr("индекс массива должен быть целым числом, получен '" + idx_type.toString() + "'",
                       "Array index must be integer, got '" + idx_type.toString() + "'."),
                    tr("Используйте целочисленное выражение для индексации",
                       "Use integer value for indexing"));
    }

    SemaType res = SemaType::Any();
    if (target_type.kind == SemaTypeKind::Array || target_type.is_vec()) {
        res = target_type.element_type ? *target_type.element_type : SemaType::Any();
    } else if (target_type.is_pointer() && target_type.element_type) {
        if (target_type.element_type->is_void()) {
            res = SemaType::Int();
        } else {
            res = *target_type.element_type;
        }
    } else if (target_type.is_string()) {
        res = SemaType::Int(); // char
    }
    idx->inferred_type = res.toString();
    return res;
}

SemaType GrassSema::checkArrayLiteralExpr(const ArrayLiteralExprAST* arr) {
    SemaType elem_type = SemaType::Unknown();
    for (const auto& elem : arr->elements) {
        SemaType et = checkExpr(elem.get());
        if (elem_type.is_unknown()) {
            elem_type = et;
        } else if (!elem_type.equals(et)) {
            if (elem_type.is_numeric() && et.is_numeric()) {
                elem_type = SemaType::Float();
            } else {
                elem_type = SemaType::Any();
            }
        }
    }
    if (elem_type.is_unknown()) {
        elem_type = SemaType::Any();
    }
    SemaType res = SemaType::Array(elem_type);
    arr->inferred_type = res.toString();
    return res;
}

SemaType GrassSema::checkAllocExpr(const AllocExprAST* alloc) {
    if (alloc->size_expr) {
        SemaType sz_type = checkExpr(alloc->size_expr.get());
        if (!sz_type.is_integral() && !sz_type.is_any() && !sz_type.is_unknown()) {
            reportError(alloc->size_expr->span, "E207",
                        tr("аргумент функции 'alloc()' должен быть целым числом, получен '" + sz_type.toString() + "'",
                           "Argument to 'alloc()' must be an integer, got '" + sz_type.toString() + "'."),
                        tr("Передайте размер в байтах как целое число",
                           "Pass size in bytes as an integer"));
        }
    }
    if (alloc->is_new) {
        std::vector<SemaType> arg_types;
        for (const auto& a : alloc->ctor_args) {
            arg_types.push_back(checkExpr(a.get()));
        }
        const StructSymbol* st = findStruct(alloc->type_name);
        if (st && !st->constructors.empty()) {
            const FunctionSymbol* matched = nullptr;
            for (const auto& cs : st->constructors) {
                if (cs.params.size() == arg_types.size()) {
                    matched = &cs;
                    break;
                }
            }
            if (!matched) {
                reportError(alloc->span, "E206",
                            tr("нет подходящего конструктора для 'new " + alloc->type_name + "' с " + std::to_string(arg_types.size()) + " аргументами",
                               "No matching constructor for 'new " + alloc->type_name + "' taking " +
                               std::to_string(arg_types.size()) + " arguments."),
                            tr("Проверьте количество аргументов конструктора", "Match constructor parameter count"));
            } else {
                for (size_t i = 0; i < arg_types.size(); ++i) {
                    if (!arg_types[i].is_assignable_to(matched->params[i].second, strict_mode_)) {
                        reportError(alloc->ctor_args[i]->span, "E207",
                                    tr("аргумент " + std::to_string(i + 1) + " конструктора 'new " + alloc->type_name +
                                       "' ожидал '" + matched->params[i].second.toString() + "', но получен '" + arg_types[i].toString() + "'",
                                       "Constructor argument " + std::to_string(i + 1) + " of 'new " + alloc->type_name +
                                       "' expected '" + matched->params[i].second.toString() + "', got '" + arg_types[i].toString() + "'."),
                                    tr("Приведите аргумент к типу параметра", "Ensure argument type matches parameter"));
                    }
                }
            }
        }
    }
    return SemaType::Ptr(resolveType(alloc->type_name, 0, alloc->span));
}

SemaType GrassSema::checkFreeExpr(const FreeExprAST* free_expr) {
    SemaType tgt_type = checkExpr(free_expr->target.get());
    if (!tgt_type.is_pointer() && !tgt_type.is_any() && !tgt_type.is_unknown()) {
        reportError(free_expr->span, "E212",
                    tr("аргумент 'free()' должен быть указателем, получен '" + tgt_type.toString() + "'",
                       "Argument to 'free()' must be a pointer, got '" + tgt_type.toString() + "'."),
                    tr("Передайте указатель, выделенный через alloc() или new",
                       "Pass a pointer previously allocated with alloc()"));
    }
    return SemaType::Void();
}

SemaType GrassSema::checkCastExpr(const CastExprAST* cast) {
    (void)checkExpr(cast->expr.get());
    SemaType dst_type = resolveType(cast->target_type, cast->target_pointer_depth, cast->span);
    return dst_type;
}

SemaType GrassSema::checkSizeofExpr(const SizeofExprAST* sz) {
    if (!sz->type_name.empty()) {
        resolveType(sz->type_name, sz->pointer_depth, sz->span);
    } else if (sz->expr) {
        checkExpr(sz->expr.get());
    }
    return SemaType::Int();
}

} // namespace grass::sema
