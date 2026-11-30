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

    // Declare parameters in function scope
    for (const auto& param : sym.params) {
        if (param.second.is_vec()) {
            reportError(func->loc,
                "Parameter '" + param.first + "' of type '" + param.second.toString() +
                "' cannot be passed by value (implicit shallow copy is forbidden to prevent double-free).",
                "Pass by pointer '" + param.second.toString() + "*' instead");
        }
        VariableSymbol vsym;
        vsym.name = param.first;
        vsym.type = param.second;
        vsym.loc = func->loc;
        vsym.is_initialized = true;
        if (!current_scope_->declareVariable(vsym)) {
            reportError(func->loc, "Duplicate parameter name '" + param.first + "' in function '" + func->name + "'.", "Parameter names must be unique");
        }
    }

    if (func->body) {
        checkBlockStmt(func->body.get());

        // Check return on all control paths for non-void functions
        if (!sym.return_type.is_void() && !sym.return_type.is_any() && (func->name != "main" || strict_mode_)) {
            if (!returnsOnAllPaths(func->body.get())) {
                reportError(func->loc,
                    "Not all control paths return a value in function '" + func->name + "'.",
                    "Ensure every branch returns a value of type '" + sym.return_type.toString() + "'");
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
                reportError(m->loc,
                    "Struct '" + st->name + "' cannot declare more than one destructor.",
                    "Keep at most one destructor declaration per struct");
            }
            std::string dname = (!m->name.empty() && m->name[0] == '~') ? m->name.substr(1) : m->name;
            if (dname != st->name) {
                reportError(m->loc,
                    "Destructor name '~" + dname + "' does not match struct name '" + st->name + "'.",
                    "Rename destructor to '~" + st->name + "'");
            }
            if (!m->params.empty()) {
                reportError(m->loc,
                    "Destructor '~" + st->name + "()' cannot take any parameters.",
                    "Remove parameters from '~" + st->name + "()'");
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
        ctor_assigned_final_fields_.clear();
        enterScope(Scope::Kind::Function);

        if (!m->is_static) {
            // Add 'this' pointer in struct method scope
            VariableSymbol this_sym;
            this_sym.name = "this";
            this_sym.type = SemaType::Ptr(SemaType::CustomStruct(st->name));
            this_sym.loc = m->loc;
            this_sym.is_initialized = true;
            current_scope_->declareVariable(this_sym);
        }

        for (const auto& p : msym.params) {
            VariableSymbol vsym;
            vsym.name = p.first;
            vsym.type = p.second;
            vsym.loc = m->loc;
            vsym.is_initialized = true;
            current_scope_->declareVariable(vsym);
        }

        for (const auto& mi : m->member_inits) {
            if (m->is_constructor && current_struct_->final_fields.count(mi.member_name)) {
                ctor_assigned_final_fields_.insert(mi.member_name);
            }
            for (const auto& a : mi.args) checkExpr(a.get());
        }

        if (m->body) {
            checkBlockStmt(m->body.get());
            if (!m->is_constructor && !m->is_destructor && !msym.return_type.is_void() && !msym.return_type.is_any()) {
                if (!returnsOnAllPaths(m->body.get())) {
                    reportError(m->loc,
                        "Not all control paths return a value in method '" + m->name + "'.",
                        "Ensure every branch returns a value of type '" + msym.return_type.toString() + "'");
                }
            }
        }

        ctor_assigned_final_fields_.clear();
        exitScope();
        current_function_ = nullptr;
    }

    current_struct_ = nullptr;
}

void GrassSema::checkClassDecl(const ClassDeclAST* cls) {
    auto it = structs_.find(cls->name);
    if (it == structs_.end()) return;
    current_struct_ = &it->second;

    // Check base class existence, finality and cycle detection
    if (!cls->base_class.empty()) {
        std::unordered_set<std::string> chain;
        chain.insert(cls->name);
        std::string cur = cls->base_class;
        bool checked_direct_base = false;
        while (!cur.empty()) {
            if (chain.count(cur)) {
                reportError(cls->loc, "Cyclic inheritance detected involving class '" + cur + "' and '" + cls->name + "'.", "Remove cyclic dependency in class hierarchy");
                break;
            }
            chain.insert(cur);
            const StructSymbol* base_sym = findStruct(cur);
            if (!base_sym) {
                reportError(cls->loc, "Base class '" + cur + "' not found for class '" + cls->name + "'.", "Declare base class before inheriting");
                break;
            }
            if (!checked_direct_base) {
                checked_direct_base = true;
                if (base_sym->is_final) {
                    reportError(cls->loc,
                        "Cannot inherit from final class '" + cls->base_class + "'.",
                        "Remove 'final' from base class or do not inherit from it");
                }
            }
            cur = base_sym->base_class;
        }
    }

    int dtor_count = 0;
    for (const auto& m : cls->methods) {
        if (m->is_destructor) {
            dtor_count++;
            if (dtor_count > 1) {
                reportError(m->loc,
                    "Class '" + cls->name + "' cannot declare more than one destructor.",
                    "Keep at most one destructor declaration per class");
            }
            std::string dname = (!m->name.empty() && m->name[0] == '~') ? m->name.substr(1) : m->name;
            if (dname != cls->name) {
                reportError(m->loc,
                    "Destructor name '~" + dname + "' does not match class name '" + cls->name + "'.",
                    "Rename destructor to '~" + cls->name + "'");
            }
            if (!m->params.empty()) {
                reportError(m->loc,
                    "Destructor '~" + cls->name + "()' cannot take any parameters.",
                    "Remove parameters from '~" + cls->name + "()'");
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
        ctor_assigned_final_fields_.clear();
        enterScope(Scope::Kind::Function);

        if (!m->is_static) {
            VariableSymbol this_sym;
            this_sym.name = "this";
            this_sym.type = SemaType::Ptr(SemaType::CustomStruct(cls->name));
            this_sym.loc = m->loc;
            this_sym.is_initialized = true;
            current_scope_->declareVariable(this_sym);
        }

        for (const auto& p : msym.params) {
            VariableSymbol vsym;
            vsym.name = p.first;
            vsym.type = p.second;
            vsym.loc = m->loc;
            vsym.is_initialized = true;
            current_scope_->declareVariable(vsym);
        }

        for (const auto& mi : m->member_inits) {
            if (m->is_constructor && current_struct_->final_fields.count(mi.member_name)) {
                ctor_assigned_final_fields_.insert(mi.member_name);
            }
            for (const auto& a : mi.args) checkExpr(a.get());
        }

        if (m->body) {
            checkBlockStmt(m->body.get());
            if (!m->is_constructor && !m->is_destructor && !msym.return_type.is_void() && !msym.return_type.is_any()) {
                if (!returnsOnAllPaths(m->body.get())) {
                    reportError(m->loc,
                        "Not all control paths return a value in method '" + m->name + "'.",
                        "Ensure every branch returns a value of type '" + msym.return_type.toString() + "'");
                }
            }
        }

        ctor_assigned_final_fields_.clear();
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
        reportError(vdecl->loc,
            "Redeclaration of variable '" + vdecl->var_name + "' in the same scope.",
            "Variables cannot be redeclared in the same block");
        return;
    }

    SemaType decl_type = resolveType(vdecl->type_name, vdecl->pointer_depth, vdecl->loc);

    if (vdecl->type_name == "take" || (strict_mode_ && (vdecl->type_name == "auto" || vdecl->type_name == "var"))) {
        if (!vdecl->init_expr) {
            if (vdecl->type_name == "take") {
                reportError(vdecl->loc,
                    "Переменная через 'take' требует начального значения; укажите явный тип 'int', 'string' или другой тип",
                    "Используйте 'take " + vdecl->var_name + " = ...;' или явный тип");
            } else {
                reportError(vdecl->loc,
                    "Variable '" + vdecl->var_name + "' declared with '" + vdecl->type_name + "' must have an explicit initializer for type deduction.",
                    "Provide initializer expression");
            }
            return;
        }
        SemaType init_type = checkExpr(vdecl->init_expr.get());
        if (init_type.is_void()) {
            reportError(vdecl->loc,
                "Cannot deduce type for 'take' variable '" + vdecl->var_name + "' from 'void' expression.",
                "Initializer expression must return a non-void value");
            return;
        }
        if (init_type.is_vec()) {
            reportError(vdecl->loc,
                "Cannot shallow-copy '" + init_type.toString() + "' into 'take " + vdecl->var_name + "'.",
                "Use a pointer '&" + vdecl->var_name + "' instead of copying a RAII vec");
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
                    reportError(vdecl->loc,
                        "No matching constructor for '" + decl_type.name + "' taking " +
                        std::to_string(arg_types.size()) + " arguments.",
                        "Provide constructor arguments matching declaration");
                } else {
                    for (size_t ai = 0; ai < arg_types.size(); ++ai) {
                        if (!isAssignableTo(arg_types[ai], matched_ctor->params[ai].second)) {
                            reportError(vdecl->ctor_args[ai]->loc,
                                "Constructor argument " + std::to_string(ai + 1) + " for '" + decl_type.name +
                                "' expected '" + matched_ctor->params[ai].second.toString() +
                                "', got '" + arg_types[ai].toString() + "'.");
                        }
                    }
                }
            }
        }
    } else if (vdecl->init_expr) {
        SemaType init_type = checkExpr(vdecl->init_expr.get());
        if (decl_type.is_vec() || init_type.is_vec()) {
            reportError(vdecl->loc,
                "Cannot shallow-copy initialize '" + decl_type.toString() + " " + vdecl->var_name + "'.",
                "Declare 'vec<T>' without initializer or borrow via '" + decl_type.toString() + "*'");
        } else if (decl_type.is_any()) {
            decl_type = init_type;
        } else if (!isAssignableTo(init_type, decl_type)) {
            reportError(vdecl->loc,
                "Type mismatch in variable initialization: cannot initialize '" + decl_type.toString() +
                "' with value of type '" + init_type.toString() + "'.",
                "Ensure initializer expression matches variable type");
        }
    }

    VariableSymbol sym;
    sym.name = vdecl->var_name;
    sym.type = decl_type;
    sym.loc = vdecl->loc;
    sym.is_const = vdecl->is_const;
    sym.is_final = vdecl->is_final;
    sym.is_initialized = (vdecl->init_expr != nullptr || vdecl->is_direct_ctor);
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

    for (const auto& extra : vdecl->extra_decls) {
        checkVarDeclStmt(extra.get());
    }
}

bool GrassSema::checkMutableTarget(const ExprAST* target, const SourceLocation& loc, bool is_plain_assign) {
    if (!target) return true;
    auto check_final_field = [&](const StructSymbol* owner, const std::string& fname, bool via_this_or_bare) -> bool {
        if (!owner || !owner->final_fields.count(fname)) return true;
        if (via_this_or_bare && current_function_ && current_function_->is_constructor &&
            current_struct_ && owner->name == current_struct_->name && is_plain_assign &&
            !owner->initialized_final_fields.count(fname) && !ctor_assigned_final_fields_.count(fname)) {
            ctor_assigned_final_fields_.insert(fname);
            return true;
        }
        reportError(loc,
            "Cannot reassign final field '" + owner->name + "." + fname + "'.",
            "Final fields can only be initialized at declaration or once inside the class constructor");
        return false;
    };

    if (target->node_kind == NodeKind::VariableExpr) {
        auto var = static_cast<const VariableExprAST*>(target);
        size_t col_pos = var->name.rfind("::");
        if (col_pos != std::string::npos) {
            std::string cls_name = var->name.substr(0, col_pos);
            std::string fld_name = var->name.substr(col_pos + 2);
            for (const StructSymbol* cur = findStruct(cls_name); cur != nullptr;
                 cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
                if (cur->fields.count(fld_name)) {
                    return check_final_field(cur, fld_name, false);
                }
            }
            return true;
        }
        if (VariableSymbol* sym = current_scope_->lookupVariable(var->name)) {
            if (sym->is_const) {
                reportError(loc, "Cannot assign to const variable '" + var->name + "'.", "Const variables cannot be reassigned");
                return false;
            }
            if (sym->is_final) {
                if (!sym->is_initialized && is_plain_assign) {
                    sym->is_initialized = true;
                    return true;
                }
                reportError(loc, "Cannot reassign final variable '" + var->name + "'.", "Final variables cannot be modified after initialization");
                return false;
            }
            return true;
        }
        for (const StructSymbol* cur = current_struct_; cur != nullptr;
             cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
            if (cur->fields.count(var->name)) {
                return check_final_field(cur, var->name, true);
            }
        }
        return true;
    }

    if (target->node_kind == NodeKind::MemberAccessExpr) {
        auto mem = static_cast<const MemberAccessExprAST*>(target);
        if (!mem->object || mem->is_method_call) return true;
        bool is_this = (mem->object->node_kind == NodeKind::VariableExpr &&
                        static_cast<const VariableExprAST*>(mem->object.get())->name == "this");
        const StructSymbol* st = nullptr;
        if (!mem->is_arrow && mem->object->node_kind == NodeKind::VariableExpr) {
            auto vobj = static_cast<const VariableExprAST*>(mem->object.get());
            if (!current_scope_->lookupVariable(vobj->name)) {
                st = findStruct(vobj->name);
            }
        }
        if (!st) {
            std::string tname = mem->object->inferred_type;
            while (!tname.empty() && tname.back() == '*') tname.pop_back();
            st = findStruct(tname);
        }
        for (const StructSymbol* cur = st; cur != nullptr;
             cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
            if (cur->fields.count(mem->member)) {
                return check_final_field(cur, mem->member, is_this);
            }
        }
    }
    return true;
}

void GrassSema::checkAssignStmt(const AssignStmtAST* assign) {
    if (!assign || !assign->target) return;

    if (assign->target->node_kind == NodeKind::LiteralExpr) {
        reportError(assign->loc, "Assignment target must be an lvalue.", "Cannot assign to literal value");
        return;
    }

    SemaType tgt_type;
    if (assign->target->node_kind == NodeKind::VariableExpr) {
        auto var = static_cast<const VariableExprAST*>(assign->target.get());
        size_t col_pos = var->name.rfind("::");
        if (col_pos != std::string::npos) {
            tgt_type = checkVariableExpr(var);
        } else {
            VariableSymbol* sym = current_scope_->lookupVariable(var->name);
            if (!sym) {
                bool found_field = false;
                for (const StructSymbol* cur = current_struct_; cur != nullptr;
                     cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
                    auto fit = cur->fields.find(var->name);
                    if (fit != cur->fields.end()) {
                        if (current_function_ && current_function_->is_static && !cur->static_fields.count(var->name)) {
                            reportError(var->loc, "Cannot access non-static field '" + var->name + "' inside static method.");
                        }
                        tgt_type = fit->second;
                        found_field = true;
                        break;
                    }
                }
                if (!found_field) {
                    reportError(var->loc, "Undeclared variable '" + var->name + "'.", "Declare variable with type before using it");
                    tgt_type = SemaType::Unknown();
                }
            } else {
                tgt_type = sym->type;
            }
        }
    } else {
        tgt_type = checkExpr(assign->target.get());
    }

    checkMutableTarget(assign->target.get(), assign->loc, assign->op == TOK_ASSIGN);

    SemaType val_type = checkExpr(assign->value.get());
    if (tgt_type.is_vec() || val_type.is_vec()) {
        reportError(assign->loc,
            "Cannot shallow-copy assign value of type '" + val_type.toString() + "' to '" + tgt_type.toString() + "'.",
            "Use pointers 'vec<T>*' instead of copying RAII vec containers");
    } else if (!isAssignableTo(val_type, tgt_type)) {
        reportError(assign->loc,
            "Cannot assign value of type '" + val_type.toString() + "' to variable of type '" + tgt_type.toString() + "'.",
            "Ensure types match in assignment");
    }
}

void GrassSema::checkIfStmt(const IfStmtAST* if_stmt) {
    if (!if_stmt) return;
    SemaType cond_type = checkExpr(if_stmt->condition.get());
    if (!cond_type.is_bool() && !cond_type.is_numeric() && !cond_type.is_pointer() &&
        !cond_type.is_any() && !cond_type.is_unknown()) {
        reportError(if_stmt->loc,
            "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'.",
            "Condition must evaluate to bool or integer");
    }
    auto before_finals = ctor_assigned_final_fields_;
    checkStmt(if_stmt->then_branch.get());
    auto after_then = ctor_assigned_final_fields_;
    if (if_stmt->else_branch) {
        ctor_assigned_final_fields_ = before_finals;
        checkStmt(if_stmt->else_branch.get());
        for (const auto& f : after_then) ctor_assigned_final_fields_.insert(f);
    }
}

void GrassSema::checkWhileStmt(const WhileStmtAST* while_stmt) {
    if (!while_stmt) return;
    SemaType cond_type = checkExpr(while_stmt->condition.get());
    if (!cond_type.is_bool() && !cond_type.is_numeric() && !cond_type.is_pointer() &&
        !cond_type.is_any() && !cond_type.is_unknown()) {
        reportError(while_stmt->loc,
            "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'.",
            "Condition must evaluate to bool or integer");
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
            reportError(for_stmt->loc,
                "Condition must be boolean or numeric expression, got '" + cond_type.toString() + "'.",
                "Condition must evaluate to bool or integer");
        }
    }
    if (for_stmt->step) checkStmt(for_stmt->step.get());
    checkStmt(for_stmt->body.get());
    exitScope();
}

void GrassSema::checkReturnStmt(const ReturnStmtAST* ret_stmt) {
    if (!current_function_) {
        reportError(ret_stmt->loc, "Return statement outside of function.", "Return statements can only be used inside functions");
        return;
    }

    if (current_function_->return_type.is_void()) {
        if (ret_stmt->value) {
            reportError(ret_stmt->loc,
                "Void function '" + current_function_->name + "' cannot return a value.",
                "Remove return value or change function return type");
        }
    } else {
        if (!ret_stmt->value) {
            reportError(ret_stmt->loc,
                "Non-void function '" + current_function_->name + "' must return a value of type '" + current_function_->return_type.toString() + "'.",
                "Provide return value");
        } else {
            SemaType val_type = checkExpr(ret_stmt->value.get());
            if (!isAssignableTo(val_type, current_function_->return_type)) {
                reportError(ret_stmt->loc,
                    "Function '" + current_function_->name + "' expected return type '" + current_function_->return_type.toString() + "', but got '" + val_type.toString() + "'.",
                    "Return expression must match declared function return type");
            }
        }
    }
}

void GrassSema::checkStreamIOStmt(const StreamIOStmtAST* io_stmt) {
    for (const auto& op : io_stmt->operands) {
        checkExpr(op.get());
        if (!io_stmt->is_output) {
            checkMutableTarget(op.get(), io_stmt->loc, false);
        }
    }
}


} // namespace grass::sema
