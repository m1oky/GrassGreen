#include "native/GrassASTLowerer.h"
#include "frontend/GrassImport.h"
#include "frontend/GrassSema.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace grass::codegen {

    ir::ValueId ASTLowerer::parse_logical_or(std::string& error) {
        ir::ValueId lhs = parse_logical_and(error);
        if (!lhs) return 0;

        while (match(TOK_OR)) {
            ir::ValueId rhs = parse_logical_and(error);
            if (!rhs) return 0;
            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            ir::IRType* rt = builder_.get_function()->get_value(rhs).type;
            ir::ValueId lhs_b = (lt && lt->is_bool()) ? lhs : builder_.create_icmp_ne(lhs, builder_.create_const_int(lt ? lt : ctx_.get_i64_type(), 0));
            ir::ValueId rhs_b = (rt && rt->is_bool()) ? rhs : builder_.create_icmp_ne(rhs, builder_.create_const_int(rt ? rt : ctx_.get_i64_type(), 0));
            ir::ValueId or_res = builder_.create_or(lhs_b, rhs_b);
            lhs = builder_.create_zext(or_res, ctx_.get_i64_type());
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_logical_and(std::string& error) {
        ir::ValueId lhs = parse_bitwise_or(error);
        if (!lhs) return 0;

        while (match(TOK_AND)) {
            ir::ValueId rhs = parse_bitwise_or(error);
            if (!rhs) return 0;
            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            ir::IRType* rt = builder_.get_function()->get_value(rhs).type;
            ir::ValueId lhs_b = (lt && lt->is_bool()) ? lhs : builder_.create_icmp_ne(lhs, builder_.create_const_int(lt ? lt : ctx_.get_i64_type(), 0));
            ir::ValueId rhs_b = (rt && rt->is_bool()) ? rhs : builder_.create_icmp_ne(rhs, builder_.create_const_int(rt ? rt : ctx_.get_i64_type(), 0));
            ir::ValueId and_res = builder_.create_and(lhs_b, rhs_b);
            lhs = builder_.create_zext(and_res, ctx_.get_i64_type());
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_bitwise_or(std::string& error) {
        ir::ValueId lhs = parse_bitwise_xor(error);
        if (!lhs) return 0;

        while (match(TOK_PIPE)) {
            ir::ValueId rhs = parse_bitwise_xor(error);
            if (!rhs) return 0;
            lhs = builder_.create_or(lhs, rhs);
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_bitwise_xor(std::string& error) {
        ir::ValueId lhs = parse_bitwise_and(error);
        if (!lhs) return 0;

        while (match(TOK_CARET)) {
            ir::ValueId rhs = parse_bitwise_and(error);
            if (!rhs) return 0;
            lhs = builder_.create_xor(lhs, rhs);
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_bitwise_and(std::string& error) {
        ir::ValueId lhs = parse_equality(error);
        if (!lhs) return 0;

        while (match(TOK_AMP)) {
            ir::ValueId rhs = parse_equality(error);
            if (!rhs) return 0;
            lhs = builder_.create_and(lhs, rhs);
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_equality(std::string& error) {
        ir::ValueId lhs = parse_relational(error);
        if (!lhs) return 0;

        while (peek().kind == TOK_EQ || peek().kind == TOK_NEQ) {
            GrassTokenKind op = advance().kind;
            ir::ValueId rhs = parse_relational(error);
            if (!rhs) return 0;
            ir::IRType* t1 = builder_.get_function()->has_value(lhs) ? builder_.get_function()->get_value(lhs).type : nullptr;
            ir::IRType* t2 = builder_.get_function()->has_value(rhs) ? builder_.get_function()->get_value(rhs).type : nullptr;
            if (t1 && t2 && t1->is_pointer() && t1->element_type && t1->element_type->is_i8() &&
                t2->is_pointer() && t2->element_type && t2->element_type->is_i8()) {
                ir::ValueId eq = builder_.create_call("grass_str_eq", ctx_.get_i64_type(), {
                    coerce_type(lhs, ctx_.get_ptr_type()),
                    coerce_type(rhs, ctx_.get_ptr_type())
                });
                if (op == TOK_EQ) lhs = builder_.create_icmp_ne(eq, builder_.create_const_i64(0));
                else lhs = builder_.create_icmp_eq(eq, builder_.create_const_i64(0));
                continue;
            }
            if (t1 && t2 && ((t1->is_pointer() && t2->is_integer()) || (t1->is_integer() && t2->is_pointer()))) {
                ir::IRType* i64_t = ctx_.get_i64_type();
                lhs = coerce_type(lhs, i64_t);
                rhs = coerce_type(rhs, i64_t);
            } else {
                match_types(lhs, rhs);
            }
            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            if (lt && lt->is_floating_point()) {
                if (op == TOK_EQ) lhs = builder_.create_fcmp(ir::FCmpCond::OEQ, lhs, rhs);
                else lhs = builder_.create_fcmp(ir::FCmpCond::ONE, lhs, rhs);
            } else {
                if (op == TOK_EQ) lhs = builder_.create_icmp_eq(lhs, rhs);
                else lhs = builder_.create_icmp_ne(lhs, rhs);
            }
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_relational(std::string& error) {
        ir::ValueId lhs = parse_shift(error);
        if (!lhs) return 0;

        while (peek().kind == TOK_LT || peek().kind == TOK_LTE ||
               peek().kind == TOK_GT || peek().kind == TOK_GTE) {
            GrassTokenKind op = advance().kind;
            ir::ValueId rhs = parse_shift(error);
            if (!rhs) return 0;
            ir::IRType* t1 = builder_.get_function()->has_value(lhs) ? builder_.get_function()->get_value(lhs).type : nullptr;
            ir::IRType* t2 = builder_.get_function()->has_value(rhs) ? builder_.get_function()->get_value(rhs).type : nullptr;
            if (t1 && t2 && t1->is_pointer() && t1->element_type && t1->element_type->is_i8() &&
                t2->is_pointer() && t2->element_type && t2->element_type->is_i8()) {
                ir::ValueId eq = builder_.create_call("grass_str_eq", ctx_.get_i64_type(), {
                    coerce_type(lhs, ctx_.get_ptr_type()),
                    coerce_type(rhs, ctx_.get_ptr_type())
                });
                if (op == TOK_EQ) lhs = builder_.create_icmp_ne(eq, builder_.create_const_i64(0));
                else lhs = builder_.create_icmp_eq(eq, builder_.create_const_i64(0));
                continue;
            }
            if (t1 && t2 && ((t1->is_pointer() && t2->is_integer()) || (t1->is_integer() && t2->is_pointer()))) {
                ir::IRType* i64_t = ctx_.get_i64_type();
                lhs = coerce_type(lhs, i64_t);
                rhs = coerce_type(rhs, i64_t);
            } else {
                match_types(lhs, rhs);
            }
            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            if (lt && lt->is_floating_point()) {
                if (op == TOK_LT) lhs = builder_.create_fcmp(ir::FCmpCond::OLT, lhs, rhs);
                else if (op == TOK_LTE) lhs = builder_.create_fcmp(ir::FCmpCond::OLE, lhs, rhs);
                else if (op == TOK_GT) lhs = builder_.create_fcmp(ir::FCmpCond::OGT, lhs, rhs);
                else if (op == TOK_GTE) lhs = builder_.create_fcmp(ir::FCmpCond::OGE, lhs, rhs);
            } else {
                if (op == TOK_LT) lhs = builder_.create_icmp_slt(lhs, rhs);
                else if (op == TOK_LTE) lhs = builder_.create_icmp_sle(lhs, rhs);
                else if (op == TOK_GT) lhs = builder_.create_icmp_sgt(lhs, rhs);
                else if (op == TOK_GTE) lhs = builder_.create_icmp_sge(lhs, rhs);
            }
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_shift(std::string& error) {
        ir::ValueId lhs = parse_additive(error);
        if (!error.empty()) return 0;

        if (!in_stream_io_) {
            while (peek().kind == TOK_SHL || peek().kind == TOK_SHR) {
                GrassTokenKind op = advance().kind;
                ir::ValueId rhs = parse_additive(error);
                if (!error.empty()) return 0;
                match_types(lhs, rhs);
                if (op == TOK_SHL) lhs = builder_.create_shl(lhs, rhs);
                else lhs = builder_.create_ashr(lhs, rhs);
            }
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_additive(std::string& error) {
        ir::ValueId lhs = parse_multiplicative(error);
        if (!lhs) return 0;

        while (peek().kind == TOK_PLUS || peek().kind == TOK_MINUS) {
            GrassTokenKind op = advance().kind;
            ir::ValueId rhs = parse_multiplicative(error);
            if (!rhs) return 0;

            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            ir::IRType* rt = builder_.get_function()->get_value(rhs).type;

            // String concatenation: string + string
            if (op == TOK_PLUS && lt && lt->is_pointer() && lt->element_type && lt->element_type->is_i8() &&
                rt && rt->is_pointer() && rt->element_type && rt->element_type->is_i8()) {
                lhs = builder_.create_call("grass_str_concat", ctx_.get_ptr_type(ctx_.get_i8_type()), {
                    coerce_type(lhs, ctx_.get_ptr_type()),
                    coerce_type(rhs, ctx_.get_ptr_type())
                });
                continue;
            }

            // Pointer arithmetic: ptr + n, ptr - n
            if (lt && lt->is_pointer() && rt && rt->is_integer()) {
                uint64_t elem_sz = 8;
                if (lt->element_type) {
                    elem_sz = lt->element_type->size();
                    if (elem_sz <= 0) elem_sz = 1;
                }
                ir::IRType* i64_t = ctx_.get_i64_type();
                ir::ValueId scaled_rhs = coerce_type(rhs, i64_t);
                if (elem_sz != 1) {
                    ir::ValueId sz_val = builder_.create_const_int(i64_t, elem_sz);
                    scaled_rhs = builder_.create_mul(scaled_rhs, sz_val);
                }
                ir::ValueId ptr_i64 = coerce_type(lhs, i64_t);
                ir::ValueId res_i64 = (op == TOK_PLUS)
                    ? builder_.create_add(ptr_i64, scaled_rhs)
                    : builder_.create_sub(ptr_i64, scaled_rhs);
                lhs = builder_.create_inttoptr(res_i64, lt);
                continue;
            }
            // n + ptr
            if (op == TOK_PLUS && rt && rt->is_pointer() && lt && lt->is_integer()) {
                uint64_t elem_sz = 8;
                if (rt->element_type) {
                    elem_sz = rt->element_type->size();
                    if (elem_sz <= 0) elem_sz = 1;
                }
                ir::IRType* i64_t = ctx_.get_i64_type();
                ir::ValueId scaled_lhs = coerce_type(lhs, i64_t);
                if (elem_sz != 1) {
                    ir::ValueId sz_val = builder_.create_const_int(i64_t, elem_sz);
                    scaled_lhs = builder_.create_mul(scaled_lhs, sz_val);
                }
                ir::ValueId ptr_i64 = coerce_type(rhs, i64_t);
                ir::ValueId res_i64 = builder_.create_add(scaled_lhs, ptr_i64);
                lhs = builder_.create_inttoptr(res_i64, rt);
                continue;
            }
            // ptr1 - ptr2: (ptr1 - ptr2) / sizeof(T)
            if (op == TOK_MINUS && lt && lt->is_pointer() && rt && rt->is_pointer()) {
                uint64_t elem_sz = 8;
                if (lt->element_type) {
                    elem_sz = lt->element_type->size();
                    if (elem_sz <= 0) elem_sz = 1;
                }
                ir::IRType* i64_t = ctx_.get_i64_type();
                ir::ValueId p1_i64 = coerce_type(lhs, i64_t);
                ir::ValueId p2_i64 = coerce_type(rhs, i64_t);
                ir::ValueId diff = builder_.create_sub(p1_i64, p2_i64);
                if (elem_sz != 1) {
                    ir::ValueId sz_val = builder_.create_const_int(i64_t, elem_sz);
                    lhs = builder_.create_sdiv(diff, sz_val);
                } else {
                    lhs = diff;
                }
                continue;
            }

            match_types(lhs, rhs);
            lt = builder_.get_function()->get_value(lhs).type;
            if (lt && lt->is_i8()) {
                ir::IRType* i64_t = ctx_.get_i64_type();
                lhs = coerce_type(lhs, i64_t);
                rhs = coerce_type(rhs, i64_t);
                lt = i64_t;
            }
            if (lt && lt->is_floating_point()) {
                if (op == TOK_PLUS) lhs = builder_.create_fadd(lhs, rhs);
                else lhs = builder_.create_fsub(lhs, rhs);
            } else {
                if (op == TOK_PLUS) lhs = builder_.create_add(lhs, rhs);
                else lhs = builder_.create_sub(lhs, rhs);
            }
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_multiplicative(std::string& error) {
        ir::ValueId lhs = parse_unary(error);
        if (!lhs) return 0;

        while (peek().kind == TOK_STAR || peek().kind == TOK_SLASH || peek().kind == TOK_MOD) {
            GrassTokenKind op = advance().kind;
            ir::ValueId rhs = parse_unary(error);
            if (!rhs) return 0;
            match_types(lhs, rhs);
            ir::IRType* lt = builder_.get_function()->get_value(lhs).type;
            if (lt && lt->is_i8()) {
                ir::IRType* i64_t = ctx_.get_i64_type();
                lhs = coerce_type(lhs, i64_t);
                rhs = coerce_type(rhs, i64_t);
                lt = i64_t;
            }
            if (lt && lt->is_floating_point()) {
                if (op == TOK_STAR) lhs = builder_.create_fmul(lhs, rhs);
                else if (op == TOK_SLASH) lhs = builder_.create_fdiv(lhs, rhs);
                else lhs = builder_.create_srem(lhs, rhs);
            } else {
                if (op == TOK_STAR) lhs = builder_.create_mul(lhs, rhs);
                else if (op == TOK_SLASH) lhs = builder_.create_sdiv(lhs, rhs);
                else if (op == TOK_MOD) lhs = builder_.create_srem(lhs, rhs);
            }
        }
        return lhs;
    }

    ir::ValueId ASTLowerer::parse_unary(std::string& error) {
        // Address-of operator &var, &arr[i], &obj.field, &ptr->field, &outer.inner.field
        if (match(TOK_AMP)) {
            if (peek().kind != TOK_IDENT) {
                error = "Line " + std::to_string(peek().line) + ": Cannot take address of non-lvalue expression!";
                return 0;
            }
            std::string id = advance().text;
            const VarBinding* var = lookup_var(id);
            if (!var && (peek().kind == TOK_COLON_COLON || peek().kind == TOK_DOT) && peek(1).kind == TOK_IDENT) {
                std::string fld = peek(1).text;
                if (const VarBinding* sf = lookup_static_field(id, fld)) {
                    advance(); advance(); // ::/. field
                    last_struct_name_.clear();
                    return var_addr(sf);
                }
            }
            if (!var && !current_class_context_.empty()) {
                var = lookup_static_field(current_class_context_, id);
            }
            if (!var) { error = "Undeclared variable: " + id; return 0; }
            last_expr_is_borrowed_ptr_ = true;

            if (match(TOK_LBRACKET)) {
                ir::ValueId idx = parse_expression(error);
                if (!idx || !consume(TOK_RBRACKET, "Expected ']'", error)) return 0;
                ir::ValueId idx64 = coerce_type(idx, ctx_.get_i64_type());
                if (var->is_vec && var->vec_elem_type) {
                    ir::ValueId vec_p = (var->type && var->type->is_pointer())
                        ? builder_.create_load(var->alloca_id, id + "_vptr")
                        : var->alloca_id;
                    ir::ValueId data_ptr = emit_vec_data(vec_p, var->vec_elem_type);
                    return builder_.create_gep(data_ptr, { idx64 }, var->vec_elem_type, id + "_vec_elem_addr");
                }
                ir::ValueId arr_ptr = builder_.create_load(var->alloca_id, id + "_ptr");
                bool is_typed_ptr = (var->type && var->type->is_pointer() &&
                                     var->type->element_type && !var->type->element_type->is_void());
                if (is_typed_ptr) {
                    return builder_.create_gep(arr_ptr, { idx64 }, var->type->element_type, id + "_elem_addr");
                }
                // Dynamic GrassDynArray header has data pointer at offset +8 (index 1 of i64*)
                ir::ValueId hdr_i64 = coerce_type(arr_ptr, ctx_.get_ptr_type(ctx_.get_i64_type()));
                ir::ValueId data_slot = builder_.create_gep(hdr_i64, { builder_.create_const_i64(1) }, ctx_.get_i64_type());
                ir::ValueId data_i64 = builder_.create_load(data_slot, id + "_data");
                ir::ValueId data_ptr = coerce_type(data_i64, ctx_.get_ptr_type(ctx_.get_i64_type()));
                return builder_.create_gep(data_ptr, { idx64 }, ctx_.get_i64_type(), id + "_elem_addr");
            }

            if (peek().kind == TOK_DOT || peek().kind == TOK_ARROW) {
                ir::ValueId inst_ptr = var->alloca_id;
                if (var->type && var->type->is_pointer()) {
                    inst_ptr = builder_.create_load(var->alloca_id, id + "_ptr");
                }
                std::string sname = var->struct_type_name;
                while (match(TOK_DOT) || match(TOK_ARROW)) {
                    if (peek().kind != TOK_IDENT) {
                        error = "Expected field name after '.' or '->' in address-of!";
                        return 0;
                    }
                    std::string field_name = advance().text;
                    if (!oop_mgr_ || sname.empty()) break;
                    const auto* cd = oop_mgr_->get_class(sname);
                    const auto* fld = cd ? cd->find_field(field_name) : nullptr;
                    ir::ValueId fptr = oop_mgr_->emit_field_gep(builder_, inst_ptr, sname, field_name, field_name + "_addr");
                    if (peek().kind != TOK_DOT && peek().kind != TOK_ARROW) {
                        last_struct_name_.clear();
                        if (fld && fld->type && fld->type->is_struct()) last_struct_name_ = fld->type->struct_name;
                        return fptr;
                    }
                    if (fld && fld->type && fld->type->is_struct()) {
                        inst_ptr = fptr;
                        sname = fld->type->struct_name;
                    } else if (fld && fld->type && fld->type->is_pointer() && fld->type->element_type && fld->type->element_type->is_struct()) {
                        inst_ptr = builder_.create_load(fptr, field_name + "_ptr");
                        sname = fld->type->element_type->struct_name;
                    } else {
                        return fptr;
                    }
                }
                return inst_ptr;
            }

            if (!var->struct_type_name.empty() && var->type && var->type->is_struct()) {
                last_struct_name_ = var->struct_type_name;
            } else {
                last_struct_name_.clear();
            }
            return var->alloca_id;
        }

        // Dereference operator *ptr
        if (match(TOK_STAR)) {
            ir::ValueId ptr_val = parse_unary(error);
            if (!ptr_val) return 0;
            ir::IRType* pt = builder_.get_function()->get_value(ptr_val).type;
            if (pt && pt->is_pointer() && pt->element_type && pt->element_type->is_struct()) {
                last_struct_name_ = pt->element_type->struct_name;
            } else if (pt && pt->is_pointer() && pt->element_type && pt->element_type->is_pointer() &&
                       pt->element_type->element_type && pt->element_type->element_type->is_struct()) {
                last_struct_name_ = pt->element_type->element_type->struct_name;
            }
            return builder_.create_load(ptr_val, "deref");
        }

        // C-style cast (Type*)expr or (Type)expr
        if (peek().kind == TOK_LPAREN) {
            size_t off = 1;
            if (peek(off).kind == TOK_IDENT && (is_type_or_func_keyword(peek(off).text) || (oop_mgr_ && oop_mgr_->has_class(peek(off).text)))) {
                std::string tname = peek(off).text;
                off++;
                while (peek(off).kind == TOK_COLON_COLON) {
                    off++;
                    if (peek(off).kind == TOK_IDENT) { tname += "::" + peek(off).text; off++; } else break;
                }
                int ptr_cnt = 0;
                while (peek(off).kind == TOK_STAR) { ptr_cnt++; off++; }
                if (peek(off).kind == TOK_RPAREN) {
                    auto next_k = peek(off + 1).kind;
                    if (next_k == TOK_IDENT || next_k == TOK_NUMBER || next_k == TOK_STRING || next_k == TOK_CHAR ||
                        next_k == TOK_LPAREN || next_k == TOK_STAR || next_k == TOK_AMP ||
                        next_k == TOK_MINUS || next_k == TOK_NULLPTR) {
                        advance(); // consume '('
                        advance(); // consume base type identifier
                        while (match(TOK_COLON_COLON)) {
                            if (peek().kind == TOK_IDENT) advance();
                        }
                        ir::IRType* tgt_t = parse_type_name(tname);
                        while (match(TOK_STAR)) tgt_t = ctx_.get_ptr_type(tgt_t);
                        match(TOK_RPAREN);
                        ir::ValueId val = parse_unary(error);
                        if (!val) return 0;
                        if (tgt_t && tgt_t->is_pointer() && tgt_t->element_type && tgt_t->element_type->is_struct()) {
                            last_struct_name_ = tgt_t->element_type->struct_name;
                            last_expr_is_borrowed_ptr_ = true;
                        }
                        return coerce_type(val, tgt_t);
                    }
                }
            }
        }

        if (match(TOK_MINUS)) {
            ir::ValueId operand = parse_unary(error);
            if (!operand) return 0;
            ir::IRType* ot = builder_.get_function()->get_value(operand).type;
            if (ot && ot->is_floating_point()) {
                return builder_.create_fneg(operand);
            }
            return builder_.create_neg(operand);
        }
        if (match(TOK_NOT)) {
            ir::ValueId operand = parse_unary(error);
            if (!operand) return 0;
            ir::IRType* ot = builder_.get_function()->get_value(operand).type;
            if (ot && ot->is_bool()) {
                return builder_.create_xor(operand, builder_.create_const_i1(true));
            }
            ir::ValueId zero = builder_.create_const_int(ot ? ot : ctx_.get_i64_type(), 0);
            return builder_.create_icmp_eq(operand, zero);
        }
        if (match(TOK_TILDE)) {
            ir::ValueId operand = parse_unary(error);
            return builder_.create_not(operand);
        }
        if (match(TOK_INC) || match(TOK_DEC)) {
            bool is_inc = (tokens_[pos_ - 1].kind == TOK_INC);
            if (peek().kind != TOK_IDENT) {
                record_error_loc(peek());
                error = std::string("Expected variable or lvalue after prefix '") + (is_inc ? "++" : "--") + "'";
                return 0;
            }
            GrassToken id_tok = advance();
            std::string var_name = id_tok.text;

            // Static field prefix ++/--: ++ClassName::field or ++ClassName.field
            if ((peek().kind == TOK_COLON_COLON ||
                 (peek().kind == TOK_DOT && !lookup_var(var_name) && oop_mgr_ && oop_mgr_->has_class(var_name))) &&
                peek(1).kind == TOK_IDENT) {
                std::string f = peek(1).text;
                if (const VarBinding* sf = lookup_static_field(var_name, f)) {
                    advance(); advance();
                    return emit_inc_dec_addr(var_addr(sf), sf->type, is_inc, true, f);
                }
            }

            // Member chain prefix ++/--: ++this.pos, ++obj.field, ++a.b.c
            if (peek().kind == TOK_DOT || peek().kind == TOK_ARROW) {
                const VarBinding* obj_var = lookup_var(var_name);
                ir::ValueId inst_ptr = 0;
                std::string sname;
                if (obj_var) {
                    inst_ptr = (obj_var->type && obj_var->type->is_pointer())
                        ? builder_.create_load(obj_var->alloca_id, var_name + "_ptr")
                        : obj_var->alloca_id;
                    sname = obj_var->struct_type_name;
                } else if (!current_class_context_.empty() && oop_mgr_) {
                    const VarBinding* this_var = lookup_var("this");
                    const auto* cd = oop_mgr_->get_class(current_class_context_);
                    const auto* fld = cd ? cd->find_field(var_name) : nullptr;
                    if (this_var && fld) {
                        ir::ValueId this_ptr = builder_.create_load(this_var->alloca_id, "this_ptr");
                        if (fld->type && fld->type->is_struct()) {
                            inst_ptr = oop_mgr_->emit_field_gep(builder_, this_ptr, current_class_context_, var_name);
                            sname = fld->type->struct_name;
                        } else if (fld->type && fld->type->is_pointer() && fld->type->element_type && fld->type->element_type->is_struct()) {
                            inst_ptr = oop_mgr_->emit_load_field(builder_, this_ptr, current_class_context_, var_name);
                            sname = fld->type->element_type->struct_name;
                        }
                    }
                }
                if (!inst_ptr || !oop_mgr_ || sname.empty()) {
                    record_error_loc(id_tok);
                    error = "Undeclared object in prefix " + std::string(is_inc ? "++" : "--") + ": " + var_name;
                    return 0;
                }
                while (match(TOK_DOT) || match(TOK_ARROW)) {
                    if (peek().kind != TOK_IDENT) {
                        record_error_loc(peek());
                        error = "Expected field name after '.' or '->'!";
                        return 0;
                    }
                    std::string fname = advance().text;
                    const auto* cd = oop_mgr_->get_class(sname);
                    const auto* fld = cd ? cd->find_field(fname) : nullptr;
                    ir::ValueId fgep = oop_mgr_->emit_field_gep(builder_, inst_ptr, sname, fname, fname + "_gep");
                    if (!fld || !fgep) {
                        record_error_loc(peek(-1));
                        error = "Unknown field '" + fname + "' on '" + sname + "'";
                        return 0;
                    }
                    if (peek().kind != TOK_DOT && peek().kind != TOK_ARROW) {
                        last_struct_name_.clear();
                        return emit_inc_dec_addr(fgep, fld->type, is_inc, true, fname);
                    }
                    if (fld->type && fld->type->is_struct()) {
                        inst_ptr = fgep;
                        sname = fld->type->struct_name;
                    } else if (fld->type && fld->type->is_pointer() && fld->type->element_type && fld->type->element_type->is_struct()) {
                        inst_ptr = builder_.create_load(fgep, fname + "_ptr");
                        sname = fld->type->element_type->struct_name;
                    } else {
                        break;
                    }
                }
            }

            // Variable / implicit this field (or indexed element) prefix ++/--
            const VarBinding* var = lookup_var(var_name);
            if (!var && !current_class_context_.empty()) var = lookup_static_field(current_class_context_, var_name);
            if (var && match(TOK_LBRACKET)) {
                ir::ValueId idx = parse_expression(error);
                if (!idx || !consume(TOK_RBRACKET, "Expected ']'", error)) return 0;
                ir::ValueId idx64 = coerce_type(idx, ctx_.get_i64_type());
                if (var->is_vec && var->vec_elem_type) {
                    ir::ValueId vec_p = (var->type && var->type->is_pointer())
                        ? builder_.create_load(var->alloca_id, var_name + "_vptr")
                        : var->alloca_id;
                    ir::ValueId data_ptr = emit_vec_data(vec_p, var->vec_elem_type);
                    ir::ValueId ep = builder_.create_gep(data_ptr, { idx64 }, var->vec_elem_type, var_name + "_vec_incp");
                    return emit_inc_dec_addr(ep, var->vec_elem_type, is_inc, true, var_name);
                }
                if (var->type && var->type->is_pointer() && var->type->element_type && !var->type->element_type->is_void()) {
                    ir::ValueId arr_ptr = builder_.create_load(var->alloca_id, var_name + "_ptr");
                    ir::ValueId ep = builder_.create_gep(arr_ptr, { idx64 }, var->type->element_type, var_name + "_incp");
                    return emit_inc_dec_addr(ep, var->type->element_type, is_inc, true, var_name);
                }
            }
            if (!var && !current_class_context_.empty() && oop_mgr_) {
                const VarBinding* this_var = lookup_var("this");
                const auto* cd = oop_mgr_->get_class(current_class_context_);
                const auto* fld = (this_var && cd) ? cd->find_field(var_name) : nullptr;
                if (fld) {
                    ir::ValueId this_ptr = builder_.create_load(this_var->alloca_id, "this_ptr");
                    ir::ValueId fgep = oop_mgr_->emit_field_gep(builder_, this_ptr, current_class_context_, var_name, var_name + "_gep");
                    return emit_inc_dec_addr(fgep, fld->type, is_inc, true, var_name);
                }
            }
            if (!var) {
                record_error_loc(id_tok);
                error = "Undeclared variable: " + var_name;
                return 0;
            }
            return emit_inc_dec_addr(var_addr(var), var->type, is_inc, true, var_name);
        }

        return parse_postfix(error);
    }

    ir::ValueId ASTLowerer::parse_postfix(std::string& error) {
        ir::ValueId base = parse_primary(error);
        if (!base) return 0;

        ir::ValueId lvalue_addr = 0;
        ir::IRType* lvalue_type = nullptr;
        ir::ValueId dyn_arr_ptr = 0;
        ir::ValueId dyn_arr_idx64 = 0;
        ir::IRType* dyn_arr_et = nullptr;

        while (true) {
            if (lvalue_addr && (peek().kind == TOK_INC || peek().kind == TOK_DEC)) {
                bool is_inc = match(TOK_INC);
                if (!is_inc) match(TOK_DEC);
                base = emit_inc_dec_addr(lvalue_addr, lvalue_type, is_inc, false, "post_incdec", base);
                lvalue_addr = 0;
                lvalue_type = nullptr;
                dyn_arr_ptr = 0;
                last_struct_name_.clear();
                continue;
            }
            if (dyn_arr_ptr && (peek().kind == TOK_INC || peek().kind == TOK_DEC)) {
                bool is_inc = match(TOK_INC);
                if (!is_inc) match(TOK_DEC);
                ir::IRType* bt = builder_.get_function()->has_value(base)
                    ? builder_.get_function()->get_value(base).type : ctx_.get_i64_type();
                ir::ValueId next = (bt && bt->is_floating_point())
                    ? (is_inc ? builder_.create_fadd(base, builder_.create_const_f64(1.0))
                              : builder_.create_fsub(base, builder_.create_const_f64(1.0)))
                    : (is_inc ? builder_.create_add(base, builder_.create_const_int(bt, 1))
                              : builder_.create_sub(base, builder_.create_const_int(bt, 1)));
                ir::ValueId enc = encode_array_slot(next, dyn_arr_et);
                builder_.create_call("grass_array_set", ctx_.get_void_type(), { dyn_arr_ptr, dyn_arr_idx64, enc });
                lvalue_addr = 0;
                lvalue_type = nullptr;
                dyn_arr_ptr = 0;
                last_struct_name_.clear();
                continue;
            }
            if (match(TOK_DOT) || match(TOK_ARROW)) {
                lvalue_addr = 0;
                lvalue_type = nullptr;
                dyn_arr_ptr = 0;
                if (peek().kind != TOK_IDENT) {
                    record_error_loc(peek());
                    error = "Expected identifier after '.' or '->'!";
                    return 0;
                }
                std::string member_name = advance().text;
                std::string receiver_struct = last_struct_name_;
                if (match(TOK_LPAREN)) {
                    std::vector<ir::ValueId> args;
                    if (peek().kind != TOK_RPAREN) {
                        while (true) {
                            ir::ValueId arg = parse_expression(error);
                            if (!arg) return 0;
                            args.push_back(arg);
                            if (!match(TOK_COMMA)) break;
                        }
                    }
                    consume(TOK_RPAREN, "Expected ')' closing method call!", error);
                    if (!receiver_struct.empty() && vec_struct_meta_.count(receiver_struct)) {
                        const auto& vm = vec_struct_meta_[receiver_struct];
                        if ((member_name == "push" || member_name == "push_back") && !args.empty()) {
                            emit_vec_push(base, vm.elem_type, args[0]);
                            last_struct_name_.clear();
                            base = builder_.create_const_i64(0);
                            continue;
                        } else if (member_name == "pop" || member_name == "pop_back") {
                            emit_vec_pop(base, vm.elem_type, vm.elem_struct);
                            last_struct_name_.clear();
                            base = builder_.create_const_i64(0);
                            continue;
                        } else if (member_name == "size") {
                            last_struct_name_.clear();
                            base = emit_vec_size(base);
                            continue;
                        } else if (member_name == "capacity") {
                            last_struct_name_.clear();
                            base = emit_vec_capacity(base);
                            continue;
                        } else if (member_name == "empty") {
                            last_struct_name_.clear();
                            base = emit_vec_empty(base);
                            continue;
                        } else if (member_name == "clear") {
                            emit_vec_clear(base, vm.elem_type, vm.elem_struct);
                            last_struct_name_.clear();
                            base = builder_.create_const_i64(0);
                            continue;
                        } else if (member_name == "reserve" && !args.empty()) {
                            emit_vec_reserve(base, vm.elem_type, args[0]);
                            last_struct_name_.clear();
                            base = builder_.create_const_i64(0);
                            continue;
                        } else if (member_name == "data") {
                            base = emit_vec_data(base, vm.elem_type);
                            last_struct_name_ = vm.elem_struct;
                            continue;
                        }
                    }
                    if (member_name == "push") {
                        std::vector<ir::ValueId> push_args = { base };
                        push_args.insert(push_args.end(), args.begin(), args.end());
                        builder_.create_call("grass_array_push", ctx_.get_void_type(), push_args);
                        last_struct_name_.clear();
                        continue;
                    } else if (member_name == "len" || member_name == "size") {
                        last_struct_name_.clear();
                        base = builder_.create_call("grass_array_len", ctx_.get_i64_type(), { base });
                        continue;
                    } else if (oop_mgr_ && !receiver_struct.empty()) {
                        const auto* cd = oop_mgr_->get_class(receiver_struct);
                        const auto* md = cd ? cd->find_method(member_name) : nullptr;
                        base = oop_mgr_->emit_call_method(builder_, base, receiver_struct, member_name, args);
                        if (md && md->return_type && md->return_type->is_struct()) {
                            last_struct_name_ = md->return_type->struct_name;
                        } else if (md && md->return_type && md->return_type->is_pointer() && md->return_type->element_type && md->return_type->element_type->is_struct()) {
                            last_struct_name_ = md->return_type->element_type->struct_name;
                        } else {
                            last_struct_name_.clear();
                        }
                        continue;
                    }
                } else {
                    if (oop_mgr_ && !receiver_struct.empty()) {
                        std::string prev_struct = receiver_struct;
                        const auto* cd = oop_mgr_->get_class(prev_struct);
                        const auto* fld = cd ? cd->find_field(member_name) : nullptr;
                        std::string next_struct = "";
                        bool is_nested_val_struct = false;
                        if (fld && fld->type) {
                            if (fld->type->is_struct()) {
                                is_nested_val_struct = true;
                                next_struct = fld->type->struct_name;
                            } else if (fld->type->is_pointer() && fld->type->element_type && fld->type->element_type->is_struct()) {
                                next_struct = fld->type->element_type->struct_name;
                            }
                        }
                        ir::ValueId fgep = oop_mgr_->emit_field_gep(builder_, base, prev_struct, member_name, member_name + "_gep");
                        if (is_nested_val_struct) {
                            base = fgep;
                        } else {
                            lvalue_addr = fgep;
                            lvalue_type = fld ? fld->type : nullptr;
                            base = builder_.create_load(fgep, member_name);
                        }
                        last_struct_name_ = next_struct;
                    }
                }
                continue;
            }
            // Cast: expr as Type* or expr as Type
            if (match(TOK_AS)) {
                lvalue_addr = 0;
                lvalue_type = nullptr;
                dyn_arr_ptr = 0;
                if (peek().kind != TOK_IDENT) {
                    record_error_loc(peek());
                    error = "Expected type name after 'as'!";
                    return 0;
                }
                std::string tname = advance().text;
                while (match(TOK_COLON_COLON)) {
                    if (peek().kind == TOK_IDENT) tname += "::" + advance().text;
                }
                ir::IRType* tgt_t = parse_type_name(tname);
                while (match(TOK_STAR)) {
                    tgt_t = ctx_.get_ptr_type(tgt_t);
                }
                base = coerce_type(base, tgt_t);
                continue;
            }
            // Array or pointer subscript: base[idx]
            if (match(TOK_LBRACKET)) {
                lvalue_addr = 0;
                lvalue_type = nullptr;
                dyn_arr_ptr = 0;
                ir::ValueId idx = parse_expression(error);
                if (!idx) return 0;
                if (!consume(TOK_RBRACKET, "Expected ']' closing array index!", error)) return 0;
                ir::IRType* base_t = builder_.get_function()->has_value(base)
                    ? builder_.get_function()->get_value(base).type : nullptr;
                if (base_t && base_t->is_pointer() && base_t->element_type && base_t->element_type->is_struct() &&
                    vec_struct_meta_.count(base_t->element_type->struct_name)) {
                    const auto& vm = vec_struct_meta_[base_t->element_type->struct_name];
                    ir::IRType* elem_t = vm.elem_type;
                    ir::ValueId data_ptr = emit_vec_data(base, elem_t);
                    ir::ValueId idx64 = coerce_type(idx, ctx_.get_i64_type());
                    ir::ValueId elem_ptr = builder_.create_gep(data_ptr, { idx64 }, elem_t, "vec_idx_gep");
                    if (elem_t->is_struct()) {
                        last_struct_name_ = vm.elem_struct;
                        base = elem_ptr;
                    } else if (elem_t->is_pointer() && elem_t->element_type && elem_t->element_type->is_struct()) {
                        last_struct_name_ = elem_t->element_type->struct_name;
                        lvalue_addr = elem_ptr;
                        lvalue_type = elem_t;
                        base = builder_.create_load(elem_ptr, "vec_idx_val");
                    } else {
                        last_struct_name_.clear();
                        lvalue_addr = elem_ptr;
                        lvalue_type = elem_t;
                        base = builder_.create_load(elem_ptr, "vec_idx_val");
                    }
                } else if (base_t && base_t->is_pointer() && base_t->element_type &&
                           !base_t->element_type->is_void() && !expr_array_elem_types_.count(base)) {
                    ir::IRType* elem_t = base_t->element_type;
                    ir::ValueId idx64 = coerce_type(idx, ctx_.get_i64_type());
                    ir::ValueId elem_ptr = builder_.create_gep(base, { idx64 }, elem_t, "ptr_idx_gep");
                    if (elem_t->is_struct()) {
                        last_struct_name_ = elem_t->struct_name;
                        base = elem_ptr;
                    } else if (elem_t->is_pointer() && elem_t->element_type && elem_t->element_type->is_struct()) {
                        last_struct_name_ = elem_t->element_type->struct_name;
                        lvalue_addr = elem_ptr;
                        lvalue_type = elem_t;
                        base = builder_.create_load(elem_ptr, "ptr_idx_val");
                    } else {
                        last_struct_name_.clear();
                        lvalue_addr = elem_ptr;
                        lvalue_type = elem_t;
                        base = builder_.create_load(elem_ptr, "ptr_idx_val");
                    }
                } else {
                    ir::ValueId idx64 = coerce_type(idx, ctx_.get_i64_type());
                    ir::ValueId raw = builder_.create_call("grass_array_get", ctx_.get_i64_type(), { base, idx64 });
                    auto arr_et_it = expr_array_elem_types_.find(base);
                    ir::IRType* arr_et = (arr_et_it != expr_array_elem_types_.end()) ? arr_et_it->second : nullptr;
                    std::string arr_es = expr_array_elem_structs_.count(base) ? expr_array_elem_structs_[base] : "";
                    dyn_arr_ptr = base;
                    dyn_arr_idx64 = idx64;
                    dyn_arr_et = arr_et;
                    base = decode_array_slot(raw, arr_et, arr_es);
                }
                continue;
            }
            break;
        }
        return base;
    }

} // namespace grass::codegen
