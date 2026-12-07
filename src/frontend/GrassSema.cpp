#include "frontend/GrassSema.h"
#include <algorithm>

namespace grass::sema {

GrassSema::GrassSema(DiagnosticEngine* diag, bool lang_ru)
    : lang_ru_(lang_ru), diag_(diag) {
    registerBuiltins();
}

void GrassSema::registerBuiltins() {
    registerBuiltinsCore();
    registerBuiltinsMedia();
    registerBuiltinsSys();
}

void GrassSema::enterScope(Scope::Kind kind) {
    scope_pool_.push_back(std::make_unique<Scope>(kind, current_scope_));
    current_scope_ = scope_pool_.back().get();
}

void GrassSema::exitScope() {
    if (current_scope_) {
        current_scope_ = current_scope_->parent;
    }
}

void GrassSema::reportError(const SourceSpan& span, const std::string& code, const std::string& msg, const std::string& hint) {
    SourceManager* sm = diag_ ? diag_->sourceManager() : &SourceManager::global();
    Diagnostic d(DiagnosticSeverity::Error, DiagnosticStage::Semantic, code, span, msg, hint, sm);
    diagnostics_.push_back(d);
    if (diag_) diag_->report(d);
}

void GrassSema::reportWarning(const SourceSpan& span, const std::string& code, const std::string& msg, const std::string& hint) {
    SourceManager* sm = diag_ ? diag_->sourceManager() : &SourceManager::global();
    Diagnostic d(DiagnosticSeverity::Warning, DiagnosticStage::Semantic, code, span, msg, hint, sm);
    diagnostics_.push_back(d);
    if (diag_) diag_->report(d);
}

void GrassSema::reportError(const SourceLocation& loc, const std::string& msg, const std::string& hint) {
    reportError(loc.span, "E200", msg, hint);
}

void GrassSema::reportWarning(const SourceLocation& loc, const std::string& msg, const std::string& hint) {
    reportWarning(loc.span, "W200", msg, hint);
}

std::vector<std::string> GrassSema::collectVisibleVarCandidates() const {
    std::vector<std::string> cands;
    for (Scope* s = current_scope_; s != nullptr; s = s->parent) {
        for (const auto& kv : s->variables) cands.push_back(kv.first);
    }
    for (const StructSymbol* cur = current_struct_; cur != nullptr;
         cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
        for (const auto& kv : cur->fields) cands.push_back(kv.first);
    }
    for (const auto& kv : enums_) {
        if (!kv.second.is_scoped) {
            for (const auto& ev : kv.second.values) cands.push_back(ev.first);
        }
    }
    for (const auto& kv : functions_) {
        cands.push_back(kv.first);
    }
    return cands;
}

std::vector<std::string> GrassSema::collectCallableCandidates() const {
    std::vector<std::string> cands;
    cands.reserve(functions_.size() + structs_.size());
    for (const auto& kv : functions_) cands.push_back(kv.first);
    for (const auto& kv : structs_) cands.push_back(kv.first);
    for (const StructSymbol* cur = current_struct_; cur != nullptr;
         cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
        for (const auto& kv : cur->methods) cands.push_back(kv.first);
    }
    return cands;
}

std::vector<std::string> GrassSema::collectStructFieldCandidates(const StructSymbol* st) const {
    std::vector<std::string> cands;
    std::unordered_set<std::string> seen;
    for (const StructSymbol* cur = st; cur && !seen.count(cur->name);
         cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
        seen.insert(cur->name);
        for (const auto& kv : cur->fields) cands.push_back(kv.first);
    }
    return cands;
}

std::vector<std::string> GrassSema::collectStructMethodCandidates(const StructSymbol* st) const {
    std::vector<std::string> cands;
    std::unordered_set<std::string> seen;
    for (const StructSymbol* cur = st; cur && !seen.count(cur->name);
         cur = cur->base_class.empty() ? nullptr : findStruct(cur->base_class)) {
        seen.insert(cur->name);
        for (const auto& kv : cur->methods) cands.push_back(kv.first);
    }
    return cands;
}

std::string GrassSema::hintWithTypo(const std::string& target, const std::vector<std::string>& candidates,
                                    const std::string& fallback_ru, const std::string& fallback_en) const {
    std::string typo = DiagnosticEngine::makeTypoHint(target, candidates, lang_ru_);
    if (!typo.empty()) return typo;
    return tr(fallback_ru, fallback_en);
}

void GrassSema::printDiagnostics() const {
    if (diag_) {
        diag_->printAll(std::cerr);
        return;
    }
    DiagnosticEngine local_diag(&SourceManager::global(), lang_ru_);
    for (const auto& d : diagnostics_) {
        local_diag.report(d);
    }
    local_diag.printAll(std::cerr);
}

bool GrassSema::hasErrors() const {
    for (const auto& d : diagnostics_) {
        if (d.severity == DiagnosticSeverity::Error) return true;
    }
    return false;
}

std::string GrassSema::mangleName(const std::string& name) {
    std::string s = name;
    size_t p = 0;
    while ((p = s.find("::", p)) != std::string::npos) {
        s.replace(p, 2, "__");
        p += 2;
    }
    return s;
}

std::string GrassSema::currentNamespace() const {
    std::string ns;
    for (size_t i = 0; i < namespace_stack_.size(); ++i) {
        if (i > 0) ns += "::";
        ns += namespace_stack_[i];
    }
    return ns;
}

std::string GrassSema::qualifyName(const std::string& name) const {
    if (name.find("::") != std::string::npos) return name;
    std::string ns = currentNamespace();
    if (ns.empty()) return name;
    return ns + "::" + name;
}

const FunctionSymbol* GrassSema::findFunction(const std::string& name) const {
    // 1. Direct match
    auto it = functions_.find(name);
    if (it != functions_.end()) return &it->second;

    // 2. Mangled match
    std::string mangled = mangleName(name);
    it = functions_.find(mangled);
    if (it != functions_.end()) return &it->second;

    // 3. Namespace lookups
    if (name.find("::") == std::string::npos) {
        std::string cur_ns = currentNamespace();
        if (!cur_ns.empty()) {
            std::string q = cur_ns + "::" + name;
            it = functions_.find(q);
            if (it != functions_.end()) return &it->second;
            it = functions_.find(mangleName(q));
            if (it != functions_.end()) return &it->second;
        }

        auto us_it = using_symbols_.find(name);
        if (us_it != using_symbols_.end()) {
            it = functions_.find(us_it->second);
            if (it != functions_.end()) return &it->second;
            it = functions_.find(mangleName(us_it->second));
            if (it != functions_.end()) return &it->second;
        }

        for (const auto& ns : using_namespaces_) {
            std::string q = ns + "::" + name;
            it = functions_.find(q);
            if (it != functions_.end()) return &it->second;
            it = functions_.find(mangleName(q));
            if (it != functions_.end()) return &it->second;
        }
    } else {
        for (const auto& ns : using_namespaces_) {
            std::string q = ns + "::" + name;
            it = functions_.find(q);
            if (it != functions_.end()) return &it->second;
            it = functions_.find(mangleName(q));
            if (it != functions_.end()) return &it->second;
        }
    }
    return nullptr;
}

const StructSymbol* GrassSema::findStruct(const std::string& name) const {
    // 1. Direct match
    auto it = structs_.find(name);
    if (it != structs_.end()) return &it->second;

    // 2. Mangled match
    std::string mangled = mangleName(name);
    it = structs_.find(mangled);
    if (it != structs_.end()) return &it->second;

    // 3. Namespace lookups
    if (name.find("::") == std::string::npos) {
        std::string cur_ns = currentNamespace();
        if (!cur_ns.empty()) {
            std::string q = cur_ns + "::" + name;
            it = structs_.find(q);
            if (it != structs_.end()) return &it->second;
            it = structs_.find(mangleName(q));
            if (it != structs_.end()) return &it->second;
        }

        auto us_it = using_symbols_.find(name);
        if (us_it != using_symbols_.end()) {
            it = structs_.find(us_it->second);
            if (it != structs_.end()) return &it->second;
            it = structs_.find(mangleName(us_it->second));
            if (it != structs_.end()) return &it->second;
        }

        for (const auto& ns : using_namespaces_) {
            std::string q = ns + "::" + name;
            it = structs_.find(q);
            if (it != structs_.end()) return &it->second;
            it = structs_.find(mangleName(q));
            if (it != structs_.end()) return &it->second;
        }
    } else {
        for (const auto& ns : using_namespaces_) {
            std::string q = ns + "::" + name;
            it = structs_.find(q);
            if (it != structs_.end()) return &it->second;
            it = structs_.find(mangleName(q));
            if (it != structs_.end()) return &it->second;
        }
    }
    return nullptr;
}

const EnumSymbol* GrassSema::findEnum(const std::string& name) const {
    auto it = enums_.find(name);
    if (it != enums_.end()) return &it->second;
    std::string mangled = mangleName(name);
    it = enums_.find(mangled);
    if (it != enums_.end()) return &it->second;
    if (name.find("::") == std::string::npos) {
        std::string cur_ns = currentNamespace();
        if (!cur_ns.empty()) {
            it = enums_.find(cur_ns + "::" + name);
            if (it != enums_.end()) return &it->second;
        }
        for (const auto& ns : using_namespaces_) {
            it = enums_.find(ns + "::" + name);
            if (it != enums_.end()) return &it->second;
        }
    }
    return nullptr;
}

SemaType GrassSema::resolveType(const std::string& type_name, int ptr_depth, const SourceSpan& span) {
    SemaType base;
    if ((type_name.rfind("vec<", 0) == 0 || type_name.rfind("vector<", 0) == 0) &&
        type_name.size() >= 6 && type_name.back() == '>') {
        size_t lt = type_name.find('<');
        std::string inner = type_name.substr(lt + 1, type_name.size() - lt - 2);
        auto trim = [](std::string s) {
            size_t b = s.find_first_not_of(" \t\r\n");
            if (b == std::string::npos) return std::string();
            size_t e = s.find_last_not_of(" \t\r\n");
            return s.substr(b, e - b + 1);
        };
        inner = trim(inner);
        int inner_ptrs = 0;
        while (!inner.empty() && inner.back() == '*') {
            inner_ptrs++;
            inner.pop_back();
            inner = trim(inner);
        }
        SemaType elem_t = resolveType(inner, inner_ptrs, span);
        base = SemaType::Vec(elem_t);
    } else if (type_name == "int" || type_name == "int32" || type_name == "int64" ||
        type_name == "i32" || type_name == "i64" ||
        type_name == "int32_t" || type_name == "int64_t" ||
        type_name == "uint32_t" || type_name == "uint64_t" ||
        type_name == "u32" || type_name == "u64" ||
        type_name == "u8" || type_name == "u16" || type_name == "i8" || type_name == "i16" ||
        type_name == "uint8_t" || type_name == "uint16_t" ||
        type_name == "int8_t" || type_name == "int16_t" ||
        type_name == "uint8" || type_name == "uint16" || type_name == "uint32" || type_name == "uint64" ||
        type_name == "int8" || type_name == "int16" ||
        type_name == "char" || type_name == "byte" || type_name == "size_t" || type_name == "usize") {
        base = SemaType::Int();
    } else if (type_name == "float" || type_name == "double" || type_name == "f32" || type_name == "f64") {
        base = SemaType::Float();
    } else if (type_name == "bool") {
        base = SemaType::Bool();
    } else if (type_name == "string") {
        base = SemaType::String();
    } else if (type_name == "void") {
        base = SemaType::Void();
    } else if (type_name == "nullptr" || type_name == "null") {
        return SemaType::Nullptr();
    } else if (type_name == "var" || type_name == "auto" || type_name == "take" ||
               type_name == "set" || type_name == "let" || type_name == "fany" ||
               type_name == "invent" || type_name.empty()) {
        base = SemaType::Any();
    } else {
        if (findEnum(type_name)) {
            base = SemaType::Int();
        } else {
            const StructSymbol* st = findStruct(type_name);
            if (st) {
                base = SemaType::CustomStruct(st->name);
            } else {
                base = SemaType::CustomStruct(type_name);
            }
        }
    }

    if (ptr_depth > 0) {
        SemaType ptr = base;
        for (int i = 0; i < ptr_depth; ++i) {
            ptr = SemaType::Ptr(ptr);
        }
        return ptr;
    }
    return base;
}

bool GrassSema::isCABICompatibleType(const SemaType& type, bool allow_void,
                                     std::string& reason_ru, std::string& reason_en,
                                     std::unordered_set<std::string>* visited_structs) const {
    if (type.is_unknown()) return true;
    if (type.is_void()) {
        if (allow_void) return true;
        reason_ru = "тип 'void' недопустим в качестве значения параметра или глобальной переменной C-ABI";
        reason_en = "type 'void' is invalid as a C-ABI parameter or variable type";
        return false;
    }
    if (type.is_integral() || type.kind == SemaTypeKind::Float || type.is_bool() || type.is_string()) {
        return true;
    }
    if (type.is_pointer()) {
        if (type.element_type) {
            if (type.element_type->is_vec() || type.element_type->kind == SemaTypeKind::Array || type.element_type->is_any()) {
                reason_ru = "указатель на управляемый объект GrassGreen '" + type.toString() +
                            "' несовместим с границей C-ABI (extern \"C\" / export \"C\")";
                reason_en = "pointer to managed GrassGreen object '" + type.toString() +
                            "' is not compatible with C-ABI boundary";
                return false;
            }
        }
        return true;
    }
    if (type.is_vec()) {
        reason_ru = "управляемый контейнер '" + type.toString() +
                    "' не имеет C-совместимого представления; используйте 'ptr<T>' или базовые типы";
        reason_en = "managed container '" + type.toString() +
                    "' has no C-compatible ABI layout; use 'ptr<T>' instead";
        return false;
    }
    if (type.kind == SemaTypeKind::Array) {
        reason_ru = "динамический массив '" + type.toString() +
                    "' является управляемым объектом GrassGreen и несовместим с C-ABI";
        reason_en = "managed dynamic array '" + type.toString() +
                    "' is not compatible with C-ABI";
        return false;
    }
    if (type.is_any()) {
        reason_ru = "динамический тип 'var'/'auto'/'any' недопустим на границе C-ABI; укажите точный C-тип";
        reason_en = "dynamic type 'var'/'auto'/'any' is not allowed across C-ABI boundary; specify an explicit C type";
        return false;
    }
    if (type.is_struct()) {
        const StructSymbol* st = findStruct(type.name);
        if (!st) return true;
        if (!st->base_class.empty() || st->has_destructor || st->has_explicit_destructor) {
            reason_ru = "управляемый класс/структура '" + type.name +
                        "' (с наследованием или деструктором) несовместим(а) с C-ABI";
            reason_en = "managed class/struct '" + type.name +
                        "' with inheritance or destructor is not C-ABI compatible";
            return false;
        }
        std::unordered_set<std::string> local_vis;
        if (!visited_structs) visited_structs = &local_vis;
        if (visited_structs->count(st->name)) return true;
        visited_structs->insert(st->name);
        for (const std::string& fname : st->field_order) {
            auto fit = st->fields.find(fname);
            if (fit == st->fields.end()) continue;
            if (!isCABICompatibleType(fit->second, false, reason_ru, reason_en, visited_structs)) {
                reason_ru = "структура '" + type.name + "' содержит несовместимое с C-ABI поле '" + fname + "': " + reason_ru;
                reason_en = "struct '" + type.name + "' contains non-C-ABI field '" + fname + "': " + reason_en;
                return false;
            }
        }
        return true;
    }
    reason_ru = "тип '" + type.toString() + "' не имеет C-совместимого представления для extern \"C\" / export \"C\"";
    reason_en = "type '" + type.toString() + "' is not compatible with C-ABI";
    return false;
}

bool GrassSema::analyze(const ProgramAST& program) {
    diagnostics_.clear();
    scope_pool_.clear();
    scope_pool_.reserve(program.declarations.size() + 16);
    enums_.clear();
    functions_.reserve(program.declarations.size() + 16);
    namespace_stack_.clear();
    using_namespaces_.clear();
    using_symbols_.clear();
    current_scope_ = nullptr;
    current_function_ = nullptr;
    current_struct_ = nullptr;

    if (program.is_strict) {
        strict_mode_ = true;
    }
    uses_vdpp_ = program.uses_vdpp;

    pass1_registerDeclarations(program);
    pass2_checkProgram(program);

    return !hasErrors();
}

void GrassSema::pass1_registerDeclarations(const ProgramAST& program) {
    auto register_decl = [&](auto& self, const DeclAST* decl) -> void {
        if (!decl) return;
        if (decl->node_kind == NodeKind::EnumDecl) {
            auto en = static_cast<const EnumDeclAST*>(decl);
            std::string qname = qualifyName(en->name);
            std::string mname = mangleName(qname);
            EnumSymbol esym;
            esym.name = qname;
            esym.is_scoped = en->is_scoped;
            esym.span = en->span;
            for (const auto& entry : en->entries) {
                esym.values[entry.name] = entry.value;
            }
            enums_[qname] = esym;
            if (qname != mname) enums_[mname] = esym;
            if (en->name != qname && !enums_.count(en->name)) enums_[en->name] = esym;
        } else if (decl->node_kind == NodeKind::StructDecl) {
            auto st = static_cast<const StructDeclAST*>(decl);
            std::string qname = qualifyName(st->name);
            std::string mname = mangleName(qname);
            StructSymbol sym;
            sym.name = qname;
            sym.span = st->span;
            sym.is_packed = st->is_packed;
            sym.is_extern_cpp = st->is_extern_cpp;
            sym.is_export_cpp = st->is_export_cpp;
            for (const auto& f : st->fields) {
                SemaType ft = resolveType(f.type_name, f.pointer_depth, f.span);
                if (f.type_ref.ref_kind != RefKind::None) ft.is_reference = true;
                sym.fields[f.name] = ft;
                sym.field_access[f.name] = f.access;
                sym.field_order.push_back(f.name);
            }
            for (const auto& m : st->methods) {
                FunctionSymbol msym;
                msym.name = m->name;
                msym.return_type = (m->is_destructor || m->is_constructor)
                    ? SemaType::Void()
                    : resolveType(m->return_type, m->return_pointer_depth, m->span);
                if (m->return_type_ref.ref_kind != RefKind::None) msym.return_type.is_reference = true;
                msym.span = m->span;
                msym.is_method = true;
                msym.is_destructor = m->is_destructor;
                msym.is_const_method = m->is_const_method;
                msym.is_extern_cpp = m->is_extern_cpp || st->is_extern_cpp;
                msym.is_export_cpp = m->is_export_cpp || st->is_export_cpp;
                msym.struct_name = qname;
                msym.has_body = (m->body != nullptr);
                for (const auto& p : m->params) {
                    SemaType pt = resolveType(p.type_name, p.pointer_depth, p.span);
                    if (p.type_ref.ref_kind != RefKind::None) pt.is_reference = true;
                    msym.params.emplace_back(p.name, pt);
                }
                if (m->is_destructor) {
                    sym.has_explicit_destructor = true;
                    sym.has_destructor = true;
                }
                if (m->is_constructor) {
                    sym.constructors.push_back(msym);
                } else {
                    sym.methods[m->name] = msym;
                    sym.method_access[m->name] = m->access;
                }
            }
            structs_[qname] = sym;
            if (qname != mname) structs_[mname] = sym;
            if (st->name != qname && !structs_.count(st->name)) structs_[st->name] = sym;
        } else if (decl->node_kind == NodeKind::ClassDecl) {
            auto cls = static_cast<const ClassDeclAST*>(decl);
            std::string qname = qualifyName(cls->name);
            std::string mname = mangleName(qname);
            StructSymbol sym;
            sym.name = qname;
            sym.span = cls->span;
            sym.base_class = cls->base_class;
            sym.is_extern_cpp = cls->is_extern_cpp;
            sym.is_export_cpp = cls->is_export_cpp;
            for (const auto& f : cls->fields) {
                SemaType ft = resolveType(f.type_name, f.pointer_depth, f.span);
                if (f.type_ref.ref_kind != RefKind::None) ft.is_reference = true;
                sym.fields[f.name] = ft;
                sym.field_access[f.name] = f.access;
                sym.field_order.push_back(f.name);
            }
            for (const auto& m : cls->methods) {
                FunctionSymbol msym;
                msym.name = m->name;
                msym.return_type = (m->is_destructor || m->is_constructor)
                    ? SemaType::Void()
                    : resolveType(m->return_type, m->return_pointer_depth, m->span);
                if (m->return_type_ref.ref_kind != RefKind::None) msym.return_type.is_reference = true;
                msym.span = m->span;
                msym.is_method = true;
                msym.is_destructor = m->is_destructor;
                msym.is_const_method = m->is_const_method;
                msym.is_extern_cpp = m->is_extern_cpp || cls->is_extern_cpp;
                msym.is_export_cpp = m->is_export_cpp || cls->is_export_cpp;
                msym.struct_name = qname;
                msym.has_body = (m->body != nullptr);
                for (const auto& p : m->params) {
                    SemaType pt = resolveType(p.type_name, p.pointer_depth, p.span);
                    if (p.type_ref.ref_kind != RefKind::None) pt.is_reference = true;
                    msym.params.emplace_back(p.name, pt);
                }
                if (m->is_destructor) {
                    sym.has_explicit_destructor = true;
                    sym.has_destructor = true;
                }
                if (m->is_constructor) {
                    sym.constructors.push_back(msym);
                } else {
                    sym.methods[m->name] = msym;
                    sym.method_access[m->name] = m->access;
                }
            }
            structs_[qname] = sym;
            if (qname != mname) structs_[mname] = sym;
            if (cls->name != qname && !structs_.count(cls->name)) structs_[cls->name] = sym;
        } else if (decl->node_kind == NodeKind::FunctionDecl) {
            auto fn = static_cast<const FunctionDeclAST*>(decl);
            std::string qname = qualifyName(fn->name);
            std::string mname = mangleName(qname);
            FunctionSymbol sym;
            sym.name = qname;
            sym.return_type = resolveType(fn->return_type, fn->return_pointer_depth, fn->span);
            if (fn->return_type_ref.ref_kind != RefKind::None) sym.return_type.is_reference = true;
            sym.span = fn->span;
            sym.has_body = (fn->body != nullptr);
            sym.is_extern_c = fn->is_extern_c;
            sym.is_export_c = fn->is_export_c;
            sym.is_extern_cpp = fn->is_extern_cpp;
            sym.is_export_cpp = fn->is_export_cpp;
            sym.is_const_method = fn->is_const_method;
            sym.is_variadic = fn->is_variadic;
            for (const auto& p : fn->params) {
                SemaType pt = resolveType(p.type_name, p.pointer_depth, p.span);
                if (p.type_ref.ref_kind != RefKind::None) pt.is_reference = true;
                sym.params.emplace_back(p.name, pt);
            }
            functions_[qname] = sym;
            if (qname != mname) functions_[mname] = sym;
            if (fn->name != qname && !functions_.count(fn->name)) functions_[fn->name] = sym;
        } else if (decl->node_kind == NodeKind::NamespaceDecl) {
            auto ns = static_cast<const NamespaceDeclAST*>(decl);
            namespace_stack_.push_back(ns->name);
            for (const auto& d : ns->declarations) {
                self(self, d.get());
            }
            namespace_stack_.pop_back();
        } else if (decl->node_kind == NodeKind::UsingDecl) {
            auto u = static_cast<const UsingDeclAST*>(decl);
            if (u->is_namespace) {
                using_namespaces_.push_back(u->path);
            } else {
                size_t last_col = u->path.rfind("::");
                std::string sname = (last_col != std::string::npos) ? u->path.substr(last_col + 2) : u->path;
                using_symbols_[sname] = u->path;
            }
        } else if (decl->node_kind == NodeKind::ModuleDecl) {
            auto mod = static_cast<const ModuleDeclAST*>(decl);
            for (const auto& en : mod->enums) self(self, en.get());
            for (const auto& st : mod->structs) self(self, st.get());
            for (const auto& cls : mod->classes) self(self, cls.get());
            for (const auto& fn : mod->functions) self(self, fn.get());
        }
    };

    for (const auto& decl : program.declarations) {
        register_decl(register_decl, decl.get());
    }

    // Transitive has_destructor propagation across struct fields and base classes
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& kv : structs_) {
            if (kv.second.has_destructor) continue;
            bool need_dtor = false;
            if (!kv.second.base_class.empty()) {
                const StructSymbol* base = findStruct(kv.second.base_class);
                if (base && base->has_destructor) need_dtor = true;
            }
            if (!need_dtor) {
                for (const auto& fname : kv.second.field_order) {
                    auto fit = kv.second.fields.find(fname);
                    if (fit != kv.second.fields.end()) {
                        if (fit->second.is_vec()) {
                            need_dtor = true;
                            break;
                        }
                        if (fit->second.is_struct()) {
                            const StructSymbol* fstruct = findStruct(fit->second.name);
                            if (fstruct && fstruct->has_destructor) {
                                need_dtor = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (need_dtor) {
                kv.second.has_destructor = true;
                changed = true;
            }
        }
    }
}


} // namespace grass::sema
