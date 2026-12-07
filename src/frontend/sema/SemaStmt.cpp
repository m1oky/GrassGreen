#include "frontend/GrassSema.h"
#include <algorithm>

namespace grass::sema {

void GrassSema::pass2_checkProgram(const ProgramAST& program) {
    enterScope(Scope::Kind::Global);

    // 1. Check top-level statements
    for (const auto& stmt : program.statements) {
        checkStmt(stmt.get());
    }

    // 2. Check function bodies
    for (const auto& decl : program.declarations) {
        checkDecl(decl.get());
    }

    exitScope();
}

void GrassSema::checkDecl(const DeclAST* decl) {
    if (!decl) return;
    switch (decl->node_kind) {
        case NodeKind::FunctionDecl:
            checkFunctionDecl(static_cast<const FunctionDeclAST*>(decl));
            break;
        case NodeKind::StructDecl:
            checkStructDecl(static_cast<const StructDeclAST*>(decl));
            break;
        case NodeKind::ClassDecl:
            checkClassDecl(static_cast<const ClassDeclAST*>(decl));
            break;
        case NodeKind::ModuleDecl:
            checkModuleDecl(static_cast<const ModuleDeclAST*>(decl));
            break;
        case NodeKind::NamespaceDecl:
            checkNamespaceDecl(static_cast<const NamespaceDeclAST*>(decl));
            break;
        case NodeKind::UsingDecl:
            checkUsingDecl(static_cast<const UsingDeclAST*>(decl));
            break;
        default:
            break;
    }
}

void GrassSema::checkNamespaceDecl(const NamespaceDeclAST* ns) {
    namespace_stack_.push_back(ns->name);
    for (const auto& stmt : ns->statements) {
        checkStmt(stmt.get());
    }
    for (const auto& decl : ns->declarations) {
        checkDecl(decl.get());
    }
    namespace_stack_.pop_back();
}

void GrassSema::checkUsingDecl(const UsingDeclAST* u) {
    if (u->is_namespace) {
        using_namespaces_.push_back(u->path);
    } else {
        size_t last_col = u->path.rfind("::");
        std::string sname = (last_col != std::string::npos) ? u->path.substr(last_col + 2) : u->path;
        using_symbols_[sname] = u->path;
    }
}

void GrassSema::checkModuleDecl(const ModuleDeclAST* mod) {
    for (const auto& st : mod->structs) checkStructDecl(st.get());
    for (const auto& cls : mod->classes) checkClassDecl(cls.get());
    for (const auto& fn : mod->functions) checkFunctionDecl(fn.get());
}

void GrassSema::checkFunctionDecl(const FunctionDeclAST* func) {
    std::string qname = qualifyName(func->name);
    auto it = functions_.find(qname);
    if (it == functions_.end()) it = functions_.find(mangleName(qname));
    if (it == functions_.end()) it = functions_.find(func->name);
    if (it == functions_.end()) return;
    const FunctionSymbol& sym = it->second;

    current_function_ = &sym;
    enterScope(Scope::Kind::Function);

    if (sym.is_extern_c || sym.is_export_c) {
        std::string abi_kind = sym.is_extern_c ? "extern \"C\"" : "export \"C\"";
        std::string r_ru, r_en;
        if (!isCABICompatibleType(sym.return_type, true, r_ru, r_en)) {
            reportError(func->span, "E220",
                        "Несовместимость с C-ABI в возвращаемом типе " + abi_kind + " функции '" + func->name + "': " + r_ru,
                        "Используйте C-совместимый тип (int, u8..u64, i8..i64, usize, float, double, bool, ptr<T>, string, struct)");
        }
        for (size_t pi = 0; pi < sym.params.size(); ++pi) {
            SourceSpan pspan = (pi < func->params.size()) ? func->params[pi].span : func->span;
            std::string p_ru, p_en;
            if (!isCABICompatibleType(sym.params[pi].second, false, p_ru, p_en)) {
                reportError(pspan, "E220",
                            "Несовместимость с C-ABI в параметре '" + sym.params[pi].first + "' " + abi_kind + " функции '" + func->name + "': " + p_ru,
                            "Используйте C-совместимый тип (int, u8..u64, i8..i64, usize, float, double, bool, ptr<T>, string, struct)");
            }
        }
    }

    // Declare parameters in function scope
    for (size_t pi = 0; pi < sym.params.size(); ++pi) {
        const auto& param = sym.params[pi];
        SourceSpan pspan = (pi < func->params.size()) ? func->params[pi].span : func->span;
        if (param.second.is_vec()) {
            reportError(pspan, "E215",
                        tr("параметр '" + param.first + "' типа '" + param.second.toString() +
                           "' нельзя передавать по значению (поверхностное копирование запрещено)",
                           "Parameter '" + param.first + "' of type '" + param.second.toString() +
                           "' cannot be passed by value (implicit shallow copy is forbidden to prevent double-free)."),
                        tr("Передавайте по указателю '" + param.second.toString() + "*'",
                           "Pass by pointer '" + param.second.toString() + "*' instead"));
        }
        VariableSymbol vsym;
        vsym.name = param.first;
        vsym.type = param.second;
        vsym.span = pspan;
        vsym.is_initialized = true;
        if (!current_scope_->declareVariable(vsym)) {
            reportError(pspan, "E202",
                        tr("повторное объявление параметра '" + param.first + "' в функции '" + func->name + "'",
                           "Duplicate parameter name '" + param.first + "' in function '" + func->name + "'."),
                        tr("Имена параметров функции должны быть уникальными",
                           "Parameter names must be unique"));
        }
    }

    if (func->body) {
        checkBlockStmt(func->body.get());

        // Check return on all control paths for non-void functions
        if (!sym.return_type.is_void() && !sym.return_type.is_any() && (func->name != "main" || strict_mode_)) {
            if (!returnsOnAllPaths(func->body.get())) {
                reportError(func->span, "E208",
                            tr("не все пути выполнения возвращают значение в функции '" + func->name + "'",
                               "Not all control paths return a value in function '" + func->name + "'."),
                            tr("Убедитесь, что каждая ветка возвращает значение типа '" + sym.return_type.toString() + "'",
                               "Ensure every branch returns a value of type '" + sym.return_type.toString() + "'"));
            }
        }
    }

    exitScope();
    current_function_ = nullptr;
}

void GrassSema::checkStructDecl(const StructDeclAST* st) {
    auto it = structs_.find(qualifyName(st->name));
    if (it == structs_.end()) it = structs_.find(st->name);
    if (it == structs_.end()) return;
    current_struct_ = &it->second;

    int dtor_count = 0;
    for (const auto& m : st->methods) {
        if (m->is_destructor) {
            dtor_count++;
            if (dtor_count > 1) {
                reportError(m->span, "E216",
                            tr("структура '" + st->name + "' не может содержать больше одного деструктора",
                               "Struct '" + st->name + "' cannot declare more than one destructor."),
                            tr("Оставьте только один деструктор в структуре",
                               "Keep at most one destructor declaration per struct"));
            }
            std::string dname = (!m->name.empty() && m->name[0] == '~') ? m->name.substr(1) : m->name;
            if (dname != st->name) {
                reportError(m->span, "E216",
                            tr("имя деструктора '~" + dname + "' не совпадает с именем структуры '" + st->name + "'",
                               "Destructor name '~" + dname + "' does not match struct name '" + st->name + "'."),
                            tr("Переименуйте деструктор в '~" + st->name + "'",
                               "Rename destructor to '~" + st->name + "'"));
            }
            if (!m->params.empty()) {
                reportError(m->span, "E216",
                            tr("деструктор '~" + st->name + "()' не может принимать параметры",
                               "Destructor '~" + st->name + "()' cannot take any parameters."),
                            tr("Удалите параметры из '~" + st->name + "()'",
                               "Remove parameters from '~" + st->name + "()'"));
            }
        }
        const FunctionSymbol* msym_ptr = nullptr;
        if (m->is_constructor) {
            for (const auto& cs : current_struct_->constructors) {
                if (cs.params.size() == m->params.size()) {
                    bool same = true;
                    for (size_t pi = 0; pi < cs.params.size(); ++pi) {
                        if (cs.params[pi].first != m->params[pi].name) { same = false; break; }
                    }
                    if (same) { msym_ptr = &cs; break; }
                }
            }
            if (!msym_ptr && !current_struct_->constructors.empty()) {
                for (const auto& cs : current_struct_->constructors) {
                    if (cs.params.size() == m->params.size()) { msym_ptr = &cs; break; }
                }
            }
        } else {
            auto mit = current_struct_->methods.find(m->name);
            if (mit != current_struct_->methods.end()) msym_ptr = &mit->second;
        }
        if (!msym_ptr) continue;
        const FunctionSymbol& msym = *msym_ptr;

        current_function_ = &msym;
        enterScope(Scope::Kind::Function);

        VariableSymbol this_sym;
        this_sym.name = "this";
        this_sym.type = SemaType::Ptr(SemaType::CustomStruct(st->name));
        this_sym.span = m->span;
        this_sym.is_initialized = true;
        current_scope_->declareVariable(this_sym);

        for (size_t pi = 0; pi < msym.params.size(); ++pi) {
            const auto& p = msym.params[pi];
            VariableSymbol vsym;
            vsym.name = p.first;
            vsym.type = p.second;
            vsym.span = (pi < m->params.size()) ? m->params[pi].span : m->span;
            vsym.is_initialized = true;
            current_scope_->declareVariable(vsym);
        }

        for (const auto& mi : m->member_inits) {
            for (const auto& a : mi.args) checkExpr(a.get());
        }

        if (m->body) {
            checkBlockStmt(m->body.get());
            if (!m->is_constructor && !m->is_destructor && !msym.return_type.is_void() && !msym.return_type.is_any()) {
                if (!returnsOnAllPaths(m->body.get())) {
                    reportError(m->span, "E208",
                                tr("не все пути выполнения возвращают значение в методе '" + m->name + "'",
                                   "Not all control paths return a value in method '" + m->name + "'."),
                                tr("Убедитесь, что каждая ветка возвращает значение типа '" + msym.return_type.toString() + "'",
                                   "Ensure every branch returns a value of type '" + msym.return_type.toString() + "'"));
                }
            }
        }

        exitScope();
        current_function_ = nullptr;
    }

    current_struct_ = nullptr;
}

void GrassSema::checkClassDecl(const ClassDeclAST* cls) {
    auto it = structs_.find(qualifyName(cls->name));
    if (it == structs_.end()) it = structs_.find(cls->name);
    if (it == structs_.end()) return;
    current_struct_ = &it->second;

    if (!cls->base_class.empty()) {
        std::unordered_set<std::string> chain;
        chain.insert(cls->name);
        std::string cur = cls->base_class;
        while (!cur.empty()) {
            if (chain.count(cur)) {
                reportError(cls->span, "E216",
                            tr("обнаружено циклическое наследование между классами '" + cur + "' и '" + cls->name + "'",
                               "Cyclic inheritance detected involving class '" + cur + "' and '" + cls->name + "'."),
                            tr("Устраните циклическую зависимость в иерархии классов",
                               "Remove cyclic dependency in class hierarchy"));
                break;
            }
            chain.insert(cur);
            const StructSymbol* base_sym = findStruct(cur);
            if (!base_sym) {
                std::vector<std::string> cls_cands;
                for (const auto& kv : structs_) cls_cands.push_back(kv.first);
                reportError(cls->span, "E216",
                            tr("базовый класс '" + cur + "' не найден для класса '" + cls->name + "'",
                               "Base class '" + cur + "' not found for class '" + cls->name + "'."),
                            hintWithTypo(cur, cls_cands,
                                         "Объявите базовый класс перед наследованием",
                                         "Declare base class before inheriting"));
                break;
            }
            cur = base_sym->base_class;
        }
    }

    int dtor_count = 0;
    for (const auto& m : cls->methods) {
        if (m->is_destructor) {
            dtor_count++;
            if (dtor_count > 1) {
                reportError(m->span, "E216",
                            tr("класс '" + cls->name + "' не может содержать больше одного деструктора",
                               "Class '" + cls->name + "' cannot declare more than one destructor."),
                            tr("Оставьте только один деструктор в классе",
                               "Keep at most one destructor declaration per class"));
            }
            std::string dname = (!m->name.empty() && m->name[0] == '~') ? m->name.substr(1) : m->name;
            if (dname != cls->name) {
                reportError(m->span, "E216",
                            tr("имя деструктора '~" + dname + "' не совпадает с именем класса '" + cls->name + "'",
                               "Destructor name '~" + dname + "' does not match class name '" + cls->name + "'."),
                            tr("Переименуйте деструктор в '~" + cls->name + "'",
                               "Rename destructor to '~" + cls->name + "'"));
            }
            if (!m->params.empty()) {
                reportError(m->span, "E216",
                            tr("деструктор '~" + cls->name + "()' не может принимать параметры",
                               "Destructor '~" + cls->name + "()' cannot take any parameters."),
                            tr("Удалите параметры из '~" + cls->name + "()'",
                               "Remove parameters from '~" + cls->name + "()'"));
            }
        }
        const FunctionSymbol* msym_ptr = nullptr;
        if (m->is_constructor) {
            for (const auto& cs : current_struct_->constructors) {
                if (cs.params.size() == m->params.size()) {
                    bool same = true;
                    for (size_t pi = 0; pi < cs.params.size(); ++pi) {
                        if (cs.params[pi].first != m->params[pi].name) { same = false; break; }
                    }
                    if (same) { msym_ptr = &cs; break; }
                }
            }
            if (!msym_ptr && !current_struct_->constructors.empty()) {
                for (const auto& cs : current_struct_->constructors) {
                    if (cs.params.size() == m->params.size()) { msym_ptr = &cs; break; }
                }
            }
        } else {
            auto mit = current_struct_->methods.find(m->name);
            if (mit != current_struct_->methods.end()) msym_ptr = &mit->second;
        }
        if (!msym_ptr) continue;
        const FunctionSymbol& msym = *msym_ptr;

        current_function_ = &msym;
        enterScope(Scope::Kind::Function);

        VariableSymbol this_sym;
        this_sym.name = "this";
        this_sym.type = SemaType::Ptr(SemaType::CustomStruct(current_struct_->name));
        this_sym.span = m->span;
        this_sym.is_initialized = true;
        current_scope_->declareVariable(this_sym);

        for (size_t pi = 0; pi < msym.params.size(); ++pi) {
            const auto& p = msym.params[pi];
            VariableSymbol vsym;
            vsym.name = p.first;
            vsym.type = p.second;
            vsym.span = (pi < m->params.size()) ? m->params[pi].span : m->span;
            vsym.is_initialized = true;
            current_scope_->declareVariable(vsym);
        }

        for (const auto& mi : m->member_inits) {
            for (const auto& a : mi.args) checkExpr(a.get());
        }

        if (m->body) {
            checkBlockStmt(m->body.get());
            if (!m->is_constructor && !m->is_destructor && !msym.return_type.is_void() && !msym.return_type.is_any()) {
                if (!returnsOnAllPaths(m->body.get())) {
                    reportError(m->span, "E208",
                                tr("не все пути выполнения возвращают значение в методе '" + m->name + "'",
                                   "Not all control paths return a value in method '" + m->name + "'."),
                                tr("Убедитесь, что каждая ветка возвращает значение типа '" + msym.return_type.toString() + "'",
                                   "Ensure every branch returns a value of type '" + msym.return_type.toString() + "'"));
                }
            }
        }

        exitScope();
        current_function_ = nullptr;
    }

    current_struct_ = nullptr;
}

bool GrassSema::returnsOnAllPaths(const StmtAST* stmt) {
    if (!stmt) return false;
    switch (stmt->node_kind) {
        case NodeKind::ReturnStmt:
            return true;
        case NodeKind::BlockStmt: {
            auto block = static_cast<const BlockStmtAST*>(stmt);
            for (const auto& s : block->statements) {
                if (s->node_kind == NodeKind::ReturnStmt) return true;
                if (s->node_kind == NodeKind::BlockStmt || s->node_kind == NodeKind::IfStmt) {
                    if (returnsOnAllPaths(s.get())) return true;
                }
            }
            return false;
        }
        case NodeKind::IfStmt: {
            auto if_stmt = static_cast<const IfStmtAST*>(stmt);
            if (!if_stmt->else_branch) return false;
            return returnsOnAllPaths(if_stmt->then_branch.get()) &&
                   returnsOnAllPaths(if_stmt->else_branch.get());
        }
        default:
            return false;
    }
}

void GrassSema::checkStmt(const StmtAST* stmt) {
    if (!stmt) return;
    switch (stmt->node_kind) {
        case NodeKind::AssignStmt:
            checkAssignStmt(static_cast<const AssignStmtAST*>(stmt));
            break;
        case NodeKind::VarDeclStmt:
            checkVarDeclStmt(static_cast<const VarDeclStmtAST*>(stmt));
            break;
        case NodeKind::ExprStmt: {
            auto e = static_cast<const ExprStmtAST*>(stmt);
            checkExpr(e->expr.get());
            break;
        }
        case NodeKind::BlockStmt: {
            auto b = static_cast<const BlockStmtAST*>(stmt);
            enterScope(Scope::Kind::Block);
            checkBlockStmt(b);
            exitScope();
            break;
        }
        case NodeKind::IfStmt:
            checkIfStmt(static_cast<const IfStmtAST*>(stmt));
            break;
        case NodeKind::WhileStmt:
            checkWhileStmt(static_cast<const WhileStmtAST*>(stmt));
            break;
        case NodeKind::ForStmt:
            checkForStmt(static_cast<const ForStmtAST*>(stmt));
            break;
        case NodeKind::ReturnStmt:
            checkReturnStmt(static_cast<const ReturnStmtAST*>(stmt));
            break;
        case NodeKind::StreamIOStmt:
            checkStreamIOStmt(static_cast<const StreamIOStmtAST*>(stmt));
            break;
        case NodeKind::AsmStmt:
            break;
        default:
            break;
    }
}

void GrassSema::checkBlockStmt(const BlockStmtAST* block) {
    if (!block) return;
    for (const auto& s : block->statements) {
        checkStmt(s.get());
    }
}

void GrassSema::checkVarDeclStmt(const VarDeclStmtAST* vdecl) {
    if (current_scope_->isDeclaredInCurrentScope(vdecl->var_name)) {
        reportError(vdecl->span, "E202",
                    tr("повторное объявление переменной '" + vdecl->var_name + "' в одной области видимости",
                       "Redeclaration of variable '" + vdecl->var_name + "' in the same scope."),
                    tr("Переменные нельзя повторно объявлять в одном блоке",
                       "Variables cannot be redeclared in the same block"));
        return;
    }

    SemaType decl_type = resolveType(vdecl->type_name, vdecl->pointer_depth, vdecl->type_ref.span.isValid() ? vdecl->type_ref.span : vdecl->span);
    if (vdecl->type_ref.ref_kind != RefKind::None) decl_type.is_reference = true;

    if (vdecl->is_extern_c || vdecl->is_export_c) {
        std::string g_ru, g_en;
        if (!isCABICompatibleType(decl_type, false, g_ru, g_en)) {
            std::string abi_kind = vdecl->is_extern_c ? "extern \"C\"" : "export \"C\"";
            reportError(vdecl->span, "E220",
                        "Несовместимость с C-ABI в глобальном символе " + abi_kind + " '" + vdecl->var_name + "': " + g_ru,
                        "Экспортируемый или внешний C-символ должен иметь C-совместимый тип");
        }
    }

    if (vdecl->type_name == "take" || (strict_mode_ && (vdecl->type_name == "auto" || vdecl->type_name == "var"))) {
        if (!vdecl->init_expr) {
            reportError(vdecl->span, "E203",
                        tr("переменная '" + vdecl->var_name + "', объявленная с 'take', должна иметь инициализатор для вывода типа",
                           "Variable '" + vdecl->var_name + "' declared with 'take' must have an explicit initializer for type deduction."),
                        tr("Укажите начальное значение через '='",
                           "Provide initializer expression"));
            return;
        }
        SemaType init_type = checkExpr(vdecl->init_expr.get());
        if (init_type.is_void()) {
            reportError(vdecl->init_expr->span, "E203",
                        tr("невозможно вывести тип переменной '" + vdecl->var_name + "' из выражения типа 'void'",
                           "Cannot deduce type for 'take' variable '" + vdecl->var_name + "' from 'void' expression."),
                        tr("Выражение инициализации должно возвращать значение",
                           "Initializer expression must return a non-void value"));
            return;
        }
        if (init_type.is_vec()) {
            reportError(vdecl->init_expr->span, "E215",
                        tr("нельзя поверхностно копировать '" + init_type.toString() + "' в 'take " + vdecl->var_name + "'",
                           "Cannot shallow-copy '" + init_type.toString() + "' into 'take " + vdecl->var_name + "'."),
                        tr("Используйте указатель '&" + vdecl->var_name + "' вместо копирования RAII-вектора",
                           "Use a pointer '&" + vdecl->var_name + "' instead of copying a RAII vec"));
        }
        decl_type = init_type;
    } else if (vdecl->is_direct_ctor) {
        std::vector<SemaType> arg_types;
        for (const auto& arg : vdecl->ctor_args) {
            arg_types.push_back(checkExpr(arg.get()));
        }
        if (decl_type.is_struct()) {
            const StructSymbol* st_sym = findStruct(decl_type.name);
            if (st_sym && !st_sym->constructors.empty()) {
                const FunctionSymbol* matched_ctor = nullptr;
                for (const auto& cs : st_sym->constructors) {
                    if (cs.params.size() == arg_types.size()) {
                        matched_ctor = &cs;
                        break;
                    }
                }
                if (!matched_ctor) {
                    reportError(vdecl->span, "E206",
                                tr("нет подходящего конструктора для '" + decl_type.name + "' с " + std::to_string(arg_types.size()) + " аргументами",
                                   "No matching constructor for '" + decl_type.name + "' taking " +
                                   std::to_string(arg_types.size()) + " arguments."),
                                tr("Передайте аргументы в соответствии с объявлением конструктора",
                                   "Provide constructor arguments matching declaration"));
                } else {
                    for (size_t ai = 0; ai < arg_types.size(); ++ai) {
                        if (!arg_types[ai].is_assignable_to(matched_ctor->params[ai].second, strict_mode_)) {
                            reportError(vdecl->ctor_args[ai]->span, "E207",
                                        tr("аргумент " + std::to_string(ai + 1) + " конструктора '" + decl_type.name +
                                           "' ожидал '" + matched_ctor->params[ai].second.toString() + "', но получен '" + arg_types[ai].toString() + "'",
                                           "Constructor argument " + std::to_string(ai + 1) + " for '" + decl_type.name +
                                           "' expected '" + matched_ctor->params[ai].second.toString() +
                                           "', got '" + arg_types[ai].toString() + "'."),
                                        tr("Проверьте тип аргумента конструктора", "Ensure argument matches parameter type"));
                        }
                    }
                }
            }
        }
    } else if (vdecl->init_expr) {
        SemaType init_type = checkExpr(vdecl->init_expr.get());
        if (decl_type.is_vec() || init_type.is_vec()) {
            reportError(vdecl->span, "E215",
                        tr("нельзя инициализировать '" + decl_type.toString() + " " + vdecl->var_name + "' поверхностным копированием",
                           "Cannot shallow-copy initialize '" + decl_type.toString() + " " + vdecl->var_name + "'."),
                        tr("Объявите 'vec<T>' без инициализатора или заимствуйте через '" + decl_type.toString() + "*'",
                           "Declare 'vec<T>' without initializer or borrow via '" + decl_type.toString() + "*'"));
        } else if (decl_type.is_any()) {
            decl_type = init_type;
        } else if (!init_type.is_assignable_to(decl_type, strict_mode_)) {
            reportError(vdecl->init_expr->span, "E203",
                        tr("несовместимость типов при инициализации: нельзя присвоить '" + init_type.toString() +
                           "' переменной типа '" + decl_type.toString() + "'",
                           "Type mismatch in variable initialization: cannot initialize '" + decl_type.toString() +
                           "' with value of type '" + init_type.toString() + "'."),
                        tr("Выражение инициализации должно соответствовать типу переменной",
                           "Ensure initializer expression matches variable type"));
        }
    }

    VariableSymbol sym;
    sym.name = vdecl->var_name;
    sym.type = decl_type;
    sym.span = vdecl->span;
    sym.is_const = vdecl->is_const;
    sym.is_volatile = vdecl->is_volatile || vdecl->type_ref.is_volatile;
    sym.is_extern_c = vdecl->is_extern_c;
    sym.is_export_c = vdecl->is_export_c;
    sym.is_extern_cpp = vdecl->is_extern_cpp;
    sym.is_export_cpp = vdecl->is_export_cpp;
    sym.is_initialized = (vdecl->init_expr != nullptr || vdecl->is_direct_ctor || vdecl->is_extern_c || vdecl->is_extern_cpp);
    vdecl->inferred_type = decl_type.toString();
    current_scope_->declareVariable(sym);

    if (decl_type.is_vec()) {
        current_scope_->registerRAIIVariable(sym);
    } else if (decl_type.is_struct()) {
        const StructSymbol* st_sym = findStruct(decl_type.name);
        if (st_sym && st_sym->has_destructor) {
            current_scope_->registerRAIIVariable(sym);
        }
    }
}

void GrassSema::checkAssignStmt(const AssignStmtAST* assign) {
    if (!assign || !assign->target) return;

    if (assign->target->node_kind == NodeKind::LiteralExpr) {
        reportError(assign->target->span, "E214",
                    tr("целью присваивания должна быть изменяемая переменная (lvalue)",
                       "Assignment target must be an lvalue."),
                    tr("Нельзя присваивать значение литералу",
                       "Cannot assign to literal value"));
        return;
    }

    SemaType tgt_type;
    if (assign->target->node_kind == NodeKind::VariableExpr) {
        auto var = static_cast<const VariableExprAST*>(assign->target.get());
        VariableSymbol* sym = current_scope_->lookupVariable(var->name);
        if (!sym) {
            bool found_field = false;
            for (const StructSymbol* cur = current_struct_; cur != nullptr;
                 cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
                auto fit = cur->fields.find(var->name);
                if (fit != cur->fields.end()) {
                    tgt_type = fit->second;
                    found_field = true;
                    break;
                }
            }
            if (!found_field) {
                reportError(var->span, "E201",
                            tr("необъявленная переменная '" + var->name + "'",
                               "Undeclared variable '" + var->name + "'."),
                            hintWithTypo(var->name, collectVisibleVarCandidates(),
                                         "Объявите переменную перед использованием",
                                         "Declare variable with type before using it"));
                tgt_type = SemaType::Unknown();
            }
        } else {
            if (sym->is_const) {
                reportError(assign->span, "E214",
                            tr("нельзя изменить константную переменную '" + var->name + "'",
                               "Cannot assign to const variable '" + var->name + "'."),
                            tr("Переменные с модификатором const нельзя переприсваивать",
                               "Const variables cannot be reassigned"));
            }
            tgt_type = sym->type;
        }
    } else {
        tgt_type = checkExpr(assign->target.get());
    }

    SemaType val_type = checkExpr(assign->value.get());
    if (tgt_type.is_vec() || val_type.is_vec()) {
        reportError(assign->span, "E215",
                    tr("нельзя присвоить '" + val_type.toString() + "' переменной '" + tgt_type.toString() + "' поверхностным копированием",
                       "Cannot shallow-copy assign value of type '" + val_type.toString() + "' to '" + tgt_type.toString() + "'."),
                    tr("Используйте указатели 'vec<T>*' вместо копирования RAII-векторов",
                       "Use pointers 'vec<T>*' instead of copying RAII vec containers"));
    } else if (!val_type.is_assignable_to(tgt_type, strict_mode_)) {
        reportError(assign->value ? assign->value->span : assign->span, "E203",
                    tr("нельзя присвоить значение типа '" + val_type.toString() + "' переменной типа '" + tgt_type.toString() + "'",
                       "Cannot assign value of type '" + val_type.toString() + "' to variable of type '" + tgt_type.toString() + "'."),
                    tr("Типы в присваивании должны быть совместимы",
                       "Ensure types match in assignment"));
    }
}

void GrassSema::checkIfStmt(const IfStmtAST* if_stmt) {
    if (!if_stmt) return;
    SemaType cond_type = checkExpr(if_stmt->condition.get());
    if (!cond_type.is_bool() && !cond_type.is_numeric() && !cond_type.is_pointer() &&
        !cond_type.is_any() && !cond_type.is_unknown()) {
        reportError(if_stmt->condition ? if_stmt->condition->span : if_stmt->span, "E213",
                    tr("условие должно иметь логический или числовой тип, получен '" + cond_type.toString() + "'",
                       "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'."),
                    tr("Условие должно вычисляться в bool или число",
                       "Condition must evaluate to bool or integer"));
    }
    checkStmt(if_stmt->then_branch.get());
    if (if_stmt->else_branch) {
        checkStmt(if_stmt->else_branch.get());
    }
}

void GrassSema::checkWhileStmt(const WhileStmtAST* while_stmt) {
    if (!while_stmt) return;
    SemaType cond_type = checkExpr(while_stmt->condition.get());
    if (!cond_type.is_bool() && !cond_type.is_numeric() && !cond_type.is_pointer() &&
        !cond_type.is_any() && !cond_type.is_unknown()) {
        reportError(while_stmt->condition ? while_stmt->condition->span : while_stmt->span, "E213",
                    tr("условие цикла должно иметь логический или числовой тип, получен '" + cond_type.toString() + "'",
                       "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'."),
                    tr("Условие должно вычисляться в bool или число",
                       "Condition must evaluate to bool or integer"));
    }
    checkStmt(while_stmt->body.get());
}

void GrassSema::checkForStmt(const ForStmtAST* for_stmt) {
    if (!for_stmt) return;
    enterScope(Scope::Kind::Block);
    if (for_stmt->init) checkStmt(for_stmt->init.get());
    if (for_stmt->condition) {
        SemaType cond_type = checkExpr(for_stmt->condition.get());
        if (!cond_type.is_bool() && !cond_type.is_numeric() && !cond_type.is_pointer() &&
            !cond_type.is_any() && !cond_type.is_unknown()) {
            reportError(for_stmt->condition->span, "E213",
                        tr("условие цикла for должно иметь логический или числовой тип, получен '" + cond_type.toString() + "'",
                           "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'."),
                        tr("Условие должно вычисляться в bool или число",
                           "Condition must evaluate to bool or integer"));
        }
    }
    if (for_stmt->step) checkStmt(for_stmt->step.get());
    checkStmt(for_stmt->body.get());
    exitScope();
}

void GrassSema::checkReturnStmt(const ReturnStmtAST* ret_stmt) {
    if (!current_function_) {
        reportError(ret_stmt->span, "E209",
                    tr("оператор return вне тела функции",
                       "Return statement outside of function."),
                    tr("Оператор return можно использовать только внутри функций",
                       "Return statements can only be used inside functions"));
        return;
    }

    if (current_function_->return_type.is_void()) {
        if (ret_stmt->value) {
            reportError(ret_stmt->value->span, "E209",
                        tr("функция '" + current_function_->name + "' с типом возврата void не может возвращать значение",
                           "Void function '" + current_function_->name + "' cannot return a value."),
                        tr("Удалите возвращаемое значение или измените тип возврата функции",
                           "Remove return value or change function return type"));
        }
    } else {
        if (!ret_stmt->value) {
            reportError(ret_stmt->span, "E209",
                        tr("функция '" + current_function_->name + "' должна возвращать значение типа '" + current_function_->return_type.toString() + "'",
                           "Non-void function '" + current_function_->name + "' must return a value of type '" + current_function_->return_type.toString() + "'."),
                        tr("Укажите возвращаемое значение после return",
                           "Provide return value"));
        } else {
            SemaType val_type = checkExpr(ret_stmt->value.get());
            if (!val_type.is_assignable_to(current_function_->return_type)) {
                reportError(ret_stmt->value->span, "E203",
                            tr("функция '" + current_function_->name + "' ожидала возврат типа '" + current_function_->return_type.toString() +
                               "', но получен '" + val_type.toString() + "'",
                               "Function '" + current_function_->name + "' expected return type '" + current_function_->return_type.toString() + "', but got '" + val_type.toString() + "'."),
                            tr("Тип выражения в return должен совпадать с типом возврата функции",
                               "Return expression must match declared function return type"));
            }
        }
    }
}

void GrassSema::checkStreamIOStmt(const StreamIOStmtAST* io_stmt) {
    for (const auto& op : io_stmt->operands) {
        checkExpr(op.get());
    }
}

} // namespace grass::sema
