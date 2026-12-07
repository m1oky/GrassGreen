#include "cppabi/layout.hpp"

#include "cppabi/itanium_mangler.hpp"
#include "cppabi/msvc_mangler.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>

namespace cppabi {
namespace {

constexpr std::size_t kPointerSize = 8;
constexpr std::size_t kPointerAlign = 8;

[[nodiscard]] constexpr std::size_t align_up(std::size_t value, std::size_t align) noexcept {
    if (align <= 1) {
        return value;
    }
    const std::size_t rem = value % align;
    return rem == 0 ? value : (value + (align - rem));
}

[[nodiscard]] std::shared_ptr<const RecordDecl> retain_record_ptr(const RecordDecl& record) {
    if (auto shared = record.weak_from_this().lock()) {
        return shared;
    }
    return std::make_shared<RecordDecl>(record);
}

[[nodiscard]] std::string nominal_key(const RecordDecl& r) {
    std::string k = r.name;
    for (const auto& s : r.scopes) {
        k += "::" + s.name;
    }
    k += "#" + std::to_string(r.template_args.size());
    return k;
}

void collect_virtual_bases_dfs(
    const RecordDecl& record,
    std::vector<std::shared_ptr<const RecordDecl>>& out,
    std::unordered_set<std::string>& seen) {
    for (const auto& bs : record.effective_bases()) {
        if (!bs.base) {
            continue;
        }
        collect_virtual_bases_dfs(*bs.base, out, seen);
        if (bs.is_virtual) {
            const std::string key = nominal_key(*bs.base);
            if (seen.insert(key).second) {
                out.push_back(bs.base);
            }
        }
    }
}

void collect_all_ancestors_count(
    const RecordDecl& record,
    std::unordered_map<std::string, int>& non_virtual_counts,
    std::unordered_set<std::string>& virtual_seen) {
    for (const auto& bs : record.effective_bases()) {
        if (!bs.base) {
            continue;
        }
        const std::string key = nominal_key(*bs.base);
        if (bs.is_virtual) {
            if (virtual_seen.insert(key).second) {
                collect_all_ancestors_count(*bs.base, non_virtual_counts, virtual_seen);
            }
        } else {
            non_virtual_counts[key]++;
            collect_all_ancestors_count(*bs.base, non_virtual_counts, virtual_seen);
        }
    }
}

[[nodiscard]] bool introduces_new_virtual_in_msvc(
    const RecordDecl& record,
    const std::vector<BaseSpecifier>& direct_bases);

[[nodiscard]] bool msvc_has_virtual_method_in_chain(const RecordDecl& cls, const MethodDecl& m) {
    for (const auto& cm : cls.methods) {
        if (m.kind == FunctionKind::Destructor && cm.kind == FunctionKind::Destructor && cm.is_virtual) {
            return true;
        }
        if (m.kind == FunctionKind::Member && cm.kind == FunctionKind::Member &&
            cm.is_virtual && cm.same_virtual_signature(m)) {
            return true;
        }
    }
    for (const auto& b : cls.effective_bases()) {
        if (b.base && msvc_has_virtual_method_in_chain(*b.base, m)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool introduces_new_virtual_in_msvc(
    const RecordDecl& record,
    const std::vector<BaseSpecifier>& direct_bases) {
    for (const auto& m : record.methods) {
        if (!m.is_virtual) {
            continue;
        }
        bool found_in_base = false;
        for (const auto& b : direct_bases) {
            if (b.base && msvc_has_virtual_method_in_chain(*b.base, m)) {
                found_in_base = true;
                break;
            }
        }
        if (!found_in_base) {
            return true;
        }
    }
    if (record.special_members.has_virtual_dtor) {
        bool base_has_vdtor = false;
        for (const auto& b : direct_bases) {
            if (b.base && b.base->has_virtual_destructor()) {
                base_has_vdtor = true;
                break;
            }
        }
        if (!base_has_vdtor) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool msvc_needs_vtordisp_for_vbase(
    const RecordDecl& record,
    const RecordDecl& vbase) {
    if (!record.has_non_trivial_ctor() && !record.has_non_trivial_dtor()) {
        return false;
    }
    // Check if record (or any non-virtual base of record) declares a method or dtor overriding vbase.
    for (const auto& m : record.methods) {
        if (m.kind == FunctionKind::Destructor && vbase.has_virtual_destructor()) {
            return true;
        }
        if (m.kind == FunctionKind::Member && msvc_has_virtual_method_in_chain(vbase, m)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] FunctionDecl make_slot_function_decl(const VTableSlot& slot) {
    FunctionDecl fd;
    fd.owner = slot.defining_class;
    fd.access = slot.method.access;
    fd.is_virtual = true;
    fd.this_cv = slot.method.this_cv;
    fd.ref_qualifier = slot.method.ref_qualifier;
    fd.is_variadic = slot.method.is_variadic;
    fd.op_kind = slot.method.op_kind;
    fd.template_args = slot.method.template_args;

    switch (slot.kind) {
    case VTableSlotKind::CompleteDtor:
        fd.kind = FunctionKind::Destructor;
        fd.ctor_dtor_variant = CtorDtorVariant::Complete;
        break;
    case VTableSlotKind::DeletingDtor:
    case VTableSlotKind::ScalarDeletingDtor:
        fd.kind = FunctionKind::Destructor;
        fd.ctor_dtor_variant = CtorDtorVariant::Deleting;
        break;
    case VTableSlotKind::VirtualMethod:
        fd.kind = FunctionKind::Member;
        fd.name = slot.method.name;
        fd.return_type = slot.method.return_type;
        fd.params = slot.method.params;
        break;
    }
    return fd;
}

[[nodiscard]] std::string mangle_vtable_slot_symbol(
    const VTableSlot& slot,
    LayoutKind layout_kind,
    DataModel data_model) {
    const FunctionDecl fd = make_slot_function_decl(slot);
    if (layout_kind == LayoutKind::Itanium) {
        ItaniumMangler mangler(data_model);
        return mangler.mangle_function(fd);
    }
    MsvcMangler mangler;
    return mangler.mangle_function(fd);
}

// Finds the most-derived overrider (within `cls` and its subobjects) for a virtual method or dtor.
struct OverriderInfo {
    std::shared_ptr<const RecordDecl> overrider_class;
    std::size_t overrider_offset = 0;
    MethodDecl method;
    bool found = false;
};

struct SubobjectEntry {
    std::shared_ptr<const RecordDecl> decl;
    std::size_t offset = 0;
    bool is_virtual = false;
    bool is_primary = false;
    std::vector<std::string> base_path; // Path from most-derived to this subobject (for MSVC ??_7)
    std::optional<std::size_t> vtordisp_offset;
};

// Collects all subobjects in layout/inheritance order for overrider resolution and secondary vtables.
void collect_subobjects_for_vtable(
    const std::shared_ptr<const RecordDecl>& cls,
    const ClassLayout& cls_lay,
    std::size_t cls_offset,
    bool is_virtual_root,
    const std::vector<std::string>& path_from_most_derived,
    const std::unordered_map<std::string, std::pair<std::size_t, std::optional<std::size_t>>>& vbase_positions,
    std::vector<SubobjectEntry>& out,
    std::unordered_set<std::string>& visited_vbases) {
    SubobjectEntry self_entry;
    self_entry.decl = cls;
    self_entry.offset = cls_offset;
    self_entry.is_virtual = is_virtual_root;
    self_entry.base_path = path_from_most_derived;
    if (is_virtual_root) {
        auto it = vbase_positions.find(nominal_key(*cls));
        if (it != vbase_positions.end()) {
            self_entry.vtordisp_offset = it->second.second;
        }
    }
    out.push_back(self_entry);

    for (const auto& bl : cls_lay.base_layouts) {
        if (!bl.base_decl || !bl.layout) {
            continue;
        }
        std::vector<std::string> child_path = path_from_most_derived;
        child_path.push_back(bl.base_name);
        if (bl.is_virtual) {
            const std::string key = nominal_key(*bl.base_decl);
            if (visited_vbases.insert(key).second) {
                const auto vpos_it = vbase_positions.find(key);
                const std::size_t vb_off = (vpos_it != vbase_positions.end()) ? vpos_it->second.first : bl.offset;
                collect_subobjects_for_vtable(
                    bl.base_decl, *bl.layout, vb_off, true, child_path,
                    vbase_positions, out, visited_vbases);
            }
        } else {
            collect_subobjects_for_vtable(
                bl.base_decl, *bl.layout, cls_offset + bl.offset, false, child_path,
                vbase_positions, out, visited_vbases);
        }
    }
}

[[nodiscard]] OverriderInfo find_final_overrider(
    const RecordDecl& most_derived,
    const std::shared_ptr<const RecordDecl>& most_derived_ptr,
    const std::vector<SubobjectEntry>& subobjects,
    const MethodDecl& target,
    bool is_dtor) {
    OverriderInfo result;
    // Check most_derived first (offset 0).
    for (const auto& m : most_derived.methods) {
        if (is_dtor && m.kind == FunctionKind::Destructor) {
            result.overrider_class = most_derived_ptr;
            result.overrider_offset = 0;
            result.method = m;
            result.method.is_virtual = true;
            result.found = true;
            return result;
        }
        if (!is_dtor && m.kind == FunctionKind::Member && m.same_virtual_signature(target)) {
            result.overrider_class = most_derived_ptr;
            result.overrider_offset = 0;
            result.method = m;
            result.method.is_virtual = true;
            result.found = true;
            return result;
        }
    }
    if (is_dtor && most_derived.special_members.has_virtual_dtor) {
        result.overrider_class = most_derived_ptr;
        result.overrider_offset = 0;
        result.method = target;
        result.method.is_virtual = true;
        result.found = true;
        return result;
    }

    // Check direct/indirect subobjects in order.
    for (const auto& sub : subobjects) {
        if (sub.decl.get() == most_derived_ptr.get()) {
            continue;
        }
        for (const auto& m : sub.decl->methods) {
            if (is_dtor && m.kind == FunctionKind::Destructor && m.is_virtual) {
                result.overrider_class = sub.decl;
                result.overrider_offset = sub.offset;
                result.method = m;
                result.found = true;
                return result;
            }
            if (!is_dtor && m.kind == FunctionKind::Member && m.is_virtual && m.same_virtual_signature(target)) {
                result.overrider_class = sub.decl;
                result.overrider_offset = sub.offset;
                result.method = m;
                result.found = true;
                return result;
            }
        }
    }
    return result;
}

// Builds the base slot template for a single subobject (its own non-virtual primary chain).
[[nodiscard]] std::vector<VTableSlot> build_subobject_own_slots(
    const std::shared_ptr<const RecordDecl>& cls,
    LayoutKind layout_kind) {
    std::vector<VTableSlot> slots;
    // Collect primary non-virtual chain up from cls.
    std::vector<std::shared_ptr<const RecordDecl>> chain;
    std::shared_ptr<const RecordDecl> cur = cls;
    while (cur) {
        chain.push_back(cur);
        std::shared_ptr<const RecordDecl> next_primary;
        for (const auto& b : cur->effective_bases()) {
            if (!b.is_virtual && b.base && b.base->is_polymorphic()) {
                next_primary = b.base;
                break;
            }
        }
        cur = next_primary;
    }
    std::reverse(chain.begin(), chain.end());

    auto append_or_override_dtor = [&](const std::shared_ptr<const RecordDecl>& owner, const MethodDecl& dtor_m) {
        bool exists = false;
        for (auto& s : slots) {
            if (s.kind == VTableSlotKind::CompleteDtor ||
                s.kind == VTableSlotKind::DeletingDtor ||
                s.kind == VTableSlotKind::ScalarDeletingDtor) {
                s.defining_class = owner;
                s.defining_class_name = owner->name;
                s.method = dtor_m;
                s.is_override = true;
                exists = true;
            }
        }
        if (exists) {
            return;
        }
        if (layout_kind == LayoutKind::Itanium) {
            VTableSlot c_slot;
            c_slot.kind = VTableSlotKind::CompleteDtor;
            c_slot.method_name = "~" + owner->name;
            c_slot.defining_class = owner;
            c_slot.defining_class_name = owner->name;
            c_slot.method = dtor_m;
            slots.push_back(std::move(c_slot));

            VTableSlot d_slot;
            d_slot.kind = VTableSlotKind::DeletingDtor;
            d_slot.method_name = "~" + owner->name + " [deleting]";
            d_slot.defining_class = owner;
            d_slot.defining_class_name = owner->name;
            d_slot.method = dtor_m;
            slots.push_back(std::move(d_slot));
        } else {
            VTableSlot sd_slot;
            sd_slot.kind = VTableSlotKind::ScalarDeletingDtor;
            sd_slot.method_name = "~" + owner->name + " [scalar deleting]";
            sd_slot.defining_class = owner;
            sd_slot.defining_class_name = owner->name;
            sd_slot.method = dtor_m;
            slots.push_back(std::move(sd_slot));
        }
    };

    bool any_vdtor = false;
    for (const auto& c : chain) {
        bool handled_dtor = false;
        for (const auto& m : c->methods) {
            if (m.kind == FunctionKind::Destructor && (m.is_virtual || any_vdtor)) {
                MethodDecl dm = m;
                dm.is_virtual = true;
                append_or_override_dtor(c, dm);
                handled_dtor = true;
                any_vdtor = true;
            } else if (m.kind == FunctionKind::Member && m.is_virtual) {
                bool overridden = false;
                for (auto& s : slots) {
                    if (s.kind == VTableSlotKind::VirtualMethod && s.method.same_virtual_signature(m)) {
                        s.defining_class = c;
                        s.defining_class_name = c->name;
                        s.method = m;
                        s.is_override = true;
                        overridden = true;
                        break;
                    }
                }
                if (!overridden) {
                    VTableSlot s;
                    s.kind = VTableSlotKind::VirtualMethod;
                    s.method_name = m.name;
                    s.defining_class = c;
                    s.defining_class_name = c->name;
                    s.method = m;
                    slots.push_back(std::move(s));
                }
            }
        }
        if (!handled_dtor && (c->special_members.has_virtual_dtor || any_vdtor)) {
            MethodDecl dm;
            dm.name = "~" + c->name;
            dm.kind = FunctionKind::Destructor;
            dm.access = AccessSpecifier::Public;
            dm.is_virtual = true;
            append_or_override_dtor(c, dm);
            any_vdtor = true;
        }
    }
    return slots;
}

void populate_vtables(
    const RecordDecl& record,
    ClassLayout& layout,
    LayoutKind layout_kind,
    DataModel data_model) {
    if (!layout.has_vptr && !record.is_polymorphic()) {
        return;
    }
    const auto most_derived_ptr = retain_record_ptr(record);

    // Map virtual base offsets and vtordisp offsets in `record`.
    std::unordered_map<std::string, std::pair<std::size_t, std::optional<std::size_t>>> vbase_positions;
    for (const auto& bl : layout.base_layouts) {
        if (bl.is_virtual && bl.base_decl) {
            vbase_positions[nominal_key(*bl.base_decl)] = {bl.offset, bl.vtordisp_offset};
        }
    }

    std::vector<SubobjectEntry> subobjects;
    std::unordered_set<std::string> visited_vbases;
    collect_subobjects_for_vtable(
        most_derived_ptr, layout, 0, false, {},
        vbase_positions, subobjects, visited_vbases);

    // Helper to resolve all slots of a vtable belonging to subobject at `sub_offset`.
    auto finalize_vtable_slots = [&](
        VTableLayout& vt,
        std::vector<VTableSlot> raw_slots,
        std::size_t sub_offset,
        bool is_vbase_vtable,
        const std::optional<std::size_t>& vtordisp_off) {
        std::size_t vcall_group_idx = 0;
        bool saw_dtor_group = false;
        std::int64_t dtor_vcall_slot_offset = 0;

        for (std::size_t i = 0; i < raw_slots.size(); ++i) {
            VTableSlot& slot = raw_slots[i];
            slot.slot_index = i;
            slot.byte_offset = i * kPointerSize;

            const bool is_dtor = (slot.kind != VTableSlotKind::VirtualMethod);
            const OverriderInfo ov = find_final_overrider(record, most_derived_ptr, subobjects, slot.method, is_dtor);
            if (ov.found) {
                const bool changed_definer = (ov.overrider_class.get() != slot.defining_class.get());
                slot.is_override = slot.is_override || changed_definer || (sub_offset != 0);
                slot.defining_class = ov.overrider_class;
                slot.defining_class_name = ov.overrider_class->name;
                slot.method = ov.method;
                slot.this_adjustment = static_cast<std::int64_t>(ov.overrider_offset) -
                                       static_cast<std::int64_t>(sub_offset);
            }

            slot.mangled_symbol = mangle_vtable_slot_symbol(slot, layout_kind, data_model);

            if (is_vbase_vtable && layout_kind == LayoutKind::Itanium) {
                std::int64_t vcall_pos = 0;
                if (is_dtor && saw_dtor_group) {
                    vcall_pos = dtor_vcall_slot_offset;
                } else {
                    vcall_pos = -static_cast<std::int64_t>(24 + 8 * vcall_group_idx);
                    ++vcall_group_idx;
                    vt.vcall_offsets.push_back(slot.this_adjustment);
                    if (is_dtor) {
                        saw_dtor_group = true;
                        dtor_vcall_slot_offset = vcall_pos;
                    }
                }
                if (slot.this_adjustment != 0) {
                    slot.vcall_offset = vcall_pos;
                    ItaniumMangler mangler(data_model);
                    slot.thunk_symbol = mangler.mangle_virtual_thunk(
                        make_slot_function_decl(slot), vcall_pos, 0);
                }
            } else if (slot.this_adjustment != 0) {
                if (layout_kind == LayoutKind::Itanium) {
                    ItaniumMangler mangler(data_model);
                    slot.thunk_symbol = mangler.mangle_non_virtual_thunk(
                        make_slot_function_decl(slot), slot.this_adjustment);
                } else {
                    MsvcMangler mangler;
                    if (vtordisp_off.has_value()) {
                        const std::int64_t vtdisp = static_cast<std::int64_t>(*vtordisp_off) -
                                                    static_cast<std::int64_t>(sub_offset);
                        slot.vtordisp_offset = vtdisp;
                        slot.thunk_symbol = mangler.mangle_adjustor_thunk(
                            make_slot_function_decl(slot), 0, vtdisp);
                    } else {
                        slot.thunk_symbol = mangler.mangle_adjustor_thunk(
                            make_slot_function_decl(slot), slot.this_adjustment);
                    }
                }
            }
        }

        if (layout_kind == LayoutKind::Itanium && is_vbase_vtable) {
            std::reverse(vt.vcall_offsets.begin(), vt.vcall_offsets.end());
        }
        vt.slots = std::move(raw_slots);
    };

    // Build primary vtable at offset 0.
    std::vector<VTableSlot> primary_slots = build_subobject_own_slots(most_derived_ptr, layout_kind);

    // For Itanium, primary vtable also includes methods overridden from non-primary/virtual bases
    // and virtual destructor if most_derived overrides a virtual base dtor.
    if (layout_kind == LayoutKind::Itanium) {
        auto append_if_missing = [&](const MethodDecl& m, bool is_dtor) {
            if (is_dtor) {
                for (const auto& s : primary_slots) {
                    if (s.kind != VTableSlotKind::VirtualMethod) {
                        return;
                    }
                }
                VTableSlot c_slot{0, 0, VTableSlotKind::CompleteDtor, "~" + record.name, record.name, most_derived_ptr, m, {}, true, 0, std::nullopt, std::nullopt, {}};
                VTableSlot d_slot{0, 0, VTableSlotKind::DeletingDtor, "~" + record.name + " [deleting]", record.name, most_derived_ptr, m, {}, true, 0, std::nullopt, std::nullopt, {}};
                primary_slots.push_back(std::move(c_slot));
                primary_slots.push_back(std::move(d_slot));
                return;
            }
            for (const auto& s : primary_slots) {
                if (s.kind == VTableSlotKind::VirtualMethod && s.method.same_virtual_signature(m)) {
                    return;
                }
            }
            VTableSlot s;
            s.kind = VTableSlotKind::VirtualMethod;
            s.method_name = m.name;
            s.defining_class = most_derived_ptr;
            s.defining_class_name = record.name;
            s.method = m;
            s.method.is_virtual = true;
            primary_slots.push_back(std::move(s));
        };

        for (const auto& m : record.methods) {
            if (m.kind == FunctionKind::Destructor && record.has_virtual_destructor()) {
                MethodDecl dm = m;
                dm.is_virtual = true;
                append_if_missing(dm, true);
            } else if (m.kind == FunctionKind::Member &&
                       (m.is_virtual || m.is_override || msvc_has_virtual_method_in_chain(record, m))) {
                append_if_missing(m, false);
            }
        }
    }

    if (layout.has_vptr) {
        layout.vtable.has_vtable = true;
        layout.vtable.offset_to_top = 0;

        if (layout_kind == LayoutKind::Itanium) {
            ItaniumMangler mangler(data_model);
            layout.vtable.vtable_symbol = mangler.mangle_vtable(record);
            layout.vtable.rtti_symbol = mangler.mangle_typeinfo(record);
            for (const auto& bl : layout.base_layouts) {
                if (bl.is_virtual) {
                    layout.vtable.vbase_offsets.push_back(static_cast<std::int64_t>(bl.offset));
                }
            }
            std::reverse(layout.vtable.vbase_offsets.begin(), layout.vtable.vbase_offsets.end());
            layout.vtable.metadata_prefix_slots = 2 + layout.vtable.vbase_offsets.size();
            layout.vtable.address_point_byte_offset = layout.vtable.metadata_prefix_slots * kPointerSize;
        } else {
            MsvcMangler mangler;
            // Find primary subobject name if multiple/virtual bases exist.
            std::vector<std::string> primary_path;
            for (const auto& bl : layout.base_layouts) {
                if (!bl.is_virtual && bl.is_primary) {
                    primary_path.push_back(bl.base_name);
                    break;
                }
            }
            const bool has_multiple_vftables = layout.base_layouts.size() > 1 ||
                                               (!layout.base_layouts.empty() && layout.base_layouts[0].is_virtual);
            if (has_multiple_vftables && !primary_path.empty()) {
                layout.vtable.vtable_symbol = mangler.mangle_vtable_for_base(record, primary_path);
                layout.vtable.rtti_symbol = mangler.mangle_rtti_locator_for_base(record, primary_path);
            } else {
                layout.vtable.vtable_symbol = mangler.mangle_vtable(record);
                layout.vtable.rtti_symbol = mangler.mangle_rtti_locator(record);
            }
            layout.vtable.metadata_prefix_slots = 0;
            layout.vtable.address_point_byte_offset = 0;
        }

        finalize_vtable_slots(layout.vtable, std::move(primary_slots), 0, false, std::nullopt);
    }

    // Build secondary vtables for non-primary bases and virtual bases that have a vptr.
    std::unordered_set<std::size_t> emitted_vptr_offsets;
    if (layout.has_vptr) {
        emitted_vptr_offsets.insert(layout.vptr_offset);
    }

    for (const auto& sub : subobjects) {
        if (sub.decl.get() == most_derived_ptr.get()) {
            continue;
        }
        const ClassLayout sub_lay = compute_class_layout(*sub.decl, layout_kind, data_model);
        if (!sub_lay.has_vptr) {
            continue;
        }
        const std::size_t sub_vptr_offset = sub.offset + sub_lay.vptr_offset;
        if (!emitted_vptr_offsets.insert(sub_vptr_offset).second) {
            continue; // Primary subobject shares offset 0 already handled above.
        }

        SecondaryVTableLayout sec;
        sec.base_name = sub.decl->name;
        sec.base_offset = sub.offset;
        sec.is_virtual_base = sub.is_virtual;
        sec.offset_to_top = -static_cast<std::int64_t>(sub.offset);

        sec.vtable.has_vtable = true;
        sec.vtable.offset_to_top = sec.offset_to_top;

        std::vector<VTableSlot> sub_slots = build_subobject_own_slots(sub.decl, layout_kind);
        finalize_vtable_slots(
            sec.vtable,
            std::move(sub_slots),
            sub.offset,
            sub.is_virtual,
            sub.vtordisp_offset);

        if (layout_kind == LayoutKind::Itanium) {
            ItaniumMangler mangler(data_model);
            sec.vtable.vtable_symbol = mangler.mangle_vtable(record);
            sec.vtable.rtti_symbol = mangler.mangle_typeinfo(record);
            std::vector<std::shared_ptr<const RecordDecl>> sub_vbases;
            std::unordered_set<std::string> sub_seen;
            collect_virtual_bases_dfs(*sub.decl, sub_vbases, sub_seen);
            for (const auto& svb : sub_vbases) {
                auto vpos = vbase_positions.find(nominal_key(*svb));
                if (vpos != vbase_positions.end()) {
                    sec.vbase_offsets.push_back(
                        static_cast<std::int64_t>(vpos->second.first) - static_cast<std::int64_t>(sub.offset));
                }
            }
            std::reverse(sec.vbase_offsets.begin(), sec.vbase_offsets.end());
            sec.vcall_offsets = sec.vtable.vcall_offsets;
            sec.vtable.vbase_offsets = sec.vbase_offsets;
            sec.vtable.metadata_prefix_slots = 2 + sec.vbase_offsets.size() + sec.vcall_offsets.size();
            sec.vtable.address_point_byte_offset = sec.vtable.metadata_prefix_slots * kPointerSize;
        } else {
            MsvcMangler mangler;
            const std::vector<std::string> sub_tag =
                sub.is_virtual ? std::vector<std::string>{sub.decl->name} : sub.base_path;
            sec.vtable.vtable_symbol = mangler.mangle_vtable_for_base(record, sub_tag);
            sec.vtable.rtti_symbol = mangler.mangle_rtti_locator_for_base(record, sub_tag);
            sec.vtable.metadata_prefix_slots = 0;
            sec.vtable.address_point_byte_offset = 0;
        }

        layout.secondary_vtables.push_back(std::move(sec));
    }

    std::sort(
        layout.secondary_vtables.begin(),
        layout.secondary_vtables.end(),
        [](const SecondaryVTableLayout& a, const SecondaryVTableLayout& b) {
            return a.base_offset < b.base_offset;
        });
}

} // namespace

std::optional<std::size_t> VTableLayout::find_method_slot(
    std::string_view name,
    const MethodDecl* signature) const noexcept {
    for (const auto& slot : slots) {
        if (slot.kind != VTableSlotKind::VirtualMethod) {
            continue;
        }
        if (signature != nullptr) {
            if (slot.method.same_virtual_signature(*signature)) {
                return slot.slot_index;
            }
        } else if (slot.method_name == name) {
            return slot.slot_index;
        }
    }
    return std::nullopt;
}

std::pair<std::size_t, std::size_t> compute_type_size_align(
    const Type& type,
    LayoutKind layout_kind,
    DataModel data_model) {
    const TypeNode& node = *type.node();
    if (const auto* prim = std::get_if<PrimitiveType>(&node.payload)) {
        return {primitive_size(prim->kind, data_model), primitive_align(prim->kind, data_model)};
    }
    if (std::holds_alternative<PointerType>(node.payload) ||
        std::holds_alternative<ReferenceType>(node.payload) ||
        std::holds_alternative<FunctionType>(node.payload)) {
        return {kPointerSize, kPointerAlign};
    }
    if (const auto* arr = std::get_if<ArrayType>(&node.payload)) {
        const auto [elem_sz, elem_al] = compute_type_size_align(Type(arr->element), layout_kind, data_model);
        return {elem_sz * arr->count, elem_al};
    }
    if (const auto* rec = std::get_if<RecordType>(&node.payload)) {
        const auto decl = rec->ref.lock();
        if (!decl) {
            throw std::invalid_argument("RecordType holds expired or null RecordDecl");
        }
        const ClassLayout layout = compute_class_layout(*decl, layout_kind, data_model);
        return {layout.size, layout.alignment};
    }
    return {0, 1};
}

std::pair<std::size_t, std::size_t> compute_type_size_align(const Type& type, TargetAbi target) {
    return compute_type_size_align(type, layout_kind_for(target), data_model_for(target));
}

ClassLayout compute_class_layout(
    const RecordDecl& record,
    LayoutKind layout_kind,
    DataModel data_model) {
    ClassLayout layout;
    layout.record_name = record.name;

    if (record.kind == RecordKind::Union) {
        std::size_t max_size = 0;
        std::size_t max_align = 1;
        layout.fields.reserve(record.fields.size());
        for (const auto& f : record.fields) {
            const auto [f_size, f_align] = compute_type_size_align(f.type, layout_kind, data_model);
            max_size = std::max(max_size, f_size);
            max_align = std::max(max_align, f_align);
            layout.fields.push_back(FieldLayout{f.name, f.type, 0, f_size, f_align});
        }
        layout.alignment = max_align;
        layout.is_empty = record.fields.empty();
        if (layout.is_empty) {
            layout.size = 1;
            layout.data_size = (layout_kind == LayoutKind::Itanium) ? 1 : 0;
        } else {
            layout.size = align_up(max_size, max_align);
            layout.data_size = record.is_pod_for_layout_itanium() || layout_kind == LayoutKind::Msvc
                                   ? layout.size
                                   : max_size;
        }
        layout.non_virtual_size = layout.data_size;
        return layout;
    }

    const std::vector<BaseSpecifier> direct_bases = record.effective_bases();
    std::vector<BaseSpecifier> nv_bases;
    for (const auto& b : direct_bases) {
        if (!b.is_virtual && b.base) {
            nv_bases.push_back(b);
        }
    }

    std::vector<std::shared_ptr<const RecordDecl>> vbases;
    std::unordered_set<std::string> vbase_seen;
    collect_virtual_bases_dfs(record, vbases, vbase_seen);

    std::size_t cur_offset = 0;
    std::size_t max_align = 1;
    bool has_only_empty_bases = true;

    // Precompute non-virtual base layouts.
    std::vector<ClassLayout> nv_layouts;
    nv_layouts.reserve(nv_bases.size());
    std::optional<std::size_t> primary_idx;
    bool any_nv_has_vbptr = false;
    for (std::size_t i = 0; i < nv_bases.size(); ++i) {
        nv_layouts.push_back(compute_class_layout(*nv_bases[i].base, layout_kind, data_model));
        if (!primary_idx.has_value() && nv_layouts.back().has_vptr) {
            primary_idx = i;
        }
        if (nv_layouts.back().has_vbptr) {
            any_nv_has_vbptr = true;
        }
    }

    // Determine whether `record` allocates its own vptr / vbptr at offset 0.
    bool allocates_own_vptr = false;
    bool allocates_own_vbptr = false;
    if (!primary_idx.has_value()) {
        if (layout_kind == LayoutKind::Itanium) {
            allocates_own_vptr = record.has_own_virtual_functions() || !vbases.empty();
        } else {
            allocates_own_vptr = introduces_new_virtual_in_msvc(record, direct_bases);
        }
    }
    if (layout_kind == LayoutKind::Msvc && !vbases.empty() && !any_nv_has_vbptr) {
        allocates_own_vbptr = true;
    }

    if (allocates_own_vptr) {
        layout.has_vptr = true;
        layout.vptr_offset = 0;
        max_align = std::max(max_align, kPointerAlign);
        cur_offset = kPointerSize;
        has_only_empty_bases = false;
    } else if (primary_idx.has_value()) {
        layout.has_vptr = true;
        layout.vptr_offset = 0;
    }

    if (allocates_own_vbptr) {
        layout.has_vbptr = true;
        layout.vbptr_offset = cur_offset;
        max_align = std::max(max_align, kPointerAlign);
        cur_offset += kPointerSize;
        has_only_empty_bases = false;
    } else if (any_nv_has_vbptr) {
        layout.has_vbptr = true;
    }

    // Place non-virtual bases: primary base first (at offset 0) in Itanium & MSVC, then others in order.
    std::vector<std::size_t> nv_order;
    if (primary_idx.has_value()) {
        nv_order.push_back(*primary_idx);
    }
    for (std::size_t i = 0; i < nv_bases.size(); ++i) {
        if (!primary_idx.has_value() || i != *primary_idx) {
            nv_order.push_back(i);
        }
    }

    for (std::size_t idx : nv_order) {
        const auto& bs = nv_bases[idx];
        const auto& b_lay = nv_layouts[idx];
        auto b_lay_ptr = std::make_shared<ClassLayout>(b_lay);

        BaseLayout bl;
        bl.base_name = bs.base->name;
        bl.base_decl = bs.base;
        bl.size = b_lay.size;
        bl.is_virtual = false;
        bl.is_primary = primary_idx.has_value() && idx == *primary_idx;
        bl.layout = b_lay_ptr;

        if (b_lay.is_empty) {
            bl.offset = 0;
        } else {
            const std::size_t b_align = b_lay.alignment;
            bl.offset = (bl.is_primary && !allocates_own_vptr) ? 0 : align_up(cur_offset, b_align);
            max_align = std::max(max_align, b_align);
            const std::size_t consumed = (layout_kind == LayoutKind::Itanium)
                                             ? (b_lay.non_virtual_size > 0 ? b_lay.non_virtual_size : b_lay.data_size)
                                             : b_lay.non_virtual_size;
            cur_offset = std::max(cur_offset, bl.offset + consumed);
            has_only_empty_bases = false;
        }

        if (b_lay.has_vbptr) {
            bl.vbptr_offset = bl.offset + b_lay.vbptr_offset;
            if (bl.is_primary) {
                layout.vbptr_offset = *bl.vbptr_offset;
            }
        }

        layout.base_layouts.push_back(std::move(bl));
    }

    // Populate legacy single-base fields for 100% backward compatibility.
    if (!layout.base_layouts.empty()) {
        const BaseLayout& first = layout.base_layouts.front();
        layout.has_base = true;
        layout.base_name = first.base_name;
        layout.base_offset = first.offset;
        layout.base_size = first.size;
        layout.base_layout = first.layout;
    }

    // Place own fields.
    layout.fields.reserve(record.fields.size());
    for (const auto& f : record.fields) {
        const auto [f_size, f_align] = compute_type_size_align(f.type, layout_kind, data_model);
        max_align = std::max(max_align, f_align);
        const std::size_t offset = align_up(cur_offset, f_align);
        layout.fields.push_back(FieldLayout{f.name, f.type, offset, f_size, f_align});
        cur_offset = offset + f_size;
    }

    const bool nv_empty = !layout.has_vptr && !layout.has_vbptr && layout.fields.empty() && has_only_empty_bases;
    if (layout_kind == LayoutKind::Msvc) {
        layout.non_virtual_size = nv_empty ? 0 : align_up(cur_offset, max_align);
        cur_offset = layout.non_virtual_size;
    } else {
        layout.non_virtual_size = nv_empty ? (vbases.empty() ? 1 : 0) : cur_offset;
    }

    // Place unique virtual bases at the end.
    for (const auto& vb : vbases) {
        const ClassLayout vb_lay = compute_class_layout(*vb, layout_kind, data_model);
        auto vb_lay_ptr = std::make_shared<ClassLayout>(vb_lay);

        BaseLayout bl;
        bl.base_name = vb->name;
        bl.base_decl = vb;
        bl.size = vb_lay.size;
        bl.is_virtual = true;
        bl.is_primary = false;
        bl.layout = vb_lay_ptr;

        if (vb_lay.is_empty) {
            bl.offset = nv_empty ? 0 : cur_offset;
        } else {
            if (layout_kind == LayoutKind::Msvc && msvc_needs_vtordisp_for_vbase(record, *vb)) {
                cur_offset += 4;
                const std::size_t vb_off = align_up(cur_offset, vb_lay.alignment);
                bl.vtordisp_offset = vb_off - 4;
                bl.offset = vb_off;
            } else {
                bl.offset = align_up(cur_offset, vb_lay.alignment);
            }
            max_align = std::max(max_align, vb_lay.alignment);
            const std::size_t consumed = (layout_kind == LayoutKind::Itanium)
                                             ? vb_lay.non_virtual_size
                                             : vb_lay.non_virtual_size;
            cur_offset = bl.offset + consumed;
            has_only_empty_bases = false;
        }

        layout.base_layouts.push_back(std::move(bl));
    }

    if (!layout.has_base && !layout.base_layouts.empty()) {
        const BaseLayout& first = layout.base_layouts.front();
        layout.has_base = true;
        layout.base_name = first.base_name;
        layout.base_offset = first.offset;
        layout.base_size = first.size;
        layout.base_layout = first.layout;
    }

    layout.alignment = max_align;
    layout.is_empty = nv_empty && vbases.empty();

    if (layout.is_empty) {
        layout.size = 1;
        layout.data_size = (layout_kind == LayoutKind::Itanium) ? 1 : 0;
        layout.non_virtual_size = layout.data_size;
    } else {
        layout.size = align_up(cur_offset, max_align);
        if (layout_kind == LayoutKind::Itanium && !record.is_pod_for_layout_itanium()) {
            layout.data_size = cur_offset;
        } else {
            layout.data_size = layout.size;
        }
    }

    // Build MSVC vbtables if virtual bases are present.
    if (layout_kind == LayoutKind::Msvc && !vbases.empty()) {
        MsvcMangler mangler;
        if (allocates_own_vbptr) {
            VBTableLayout vbt;
            vbt.owner_subobject_name = record.name;
            vbt.vbtable_symbol = mangler.mangle_vbtable(record);
            vbt.vbptr_offset_in_object = layout.vbptr_offset;
            vbt.entries.push_back(VBTableEntry{
                record.name, -static_cast<std::int64_t>(layout.vbptr_offset)});
            for (const auto& bl : layout.base_layouts) {
                if (bl.is_virtual) {
                    vbt.entries.push_back(VBTableEntry{
                        bl.base_name,
                        static_cast<std::int64_t>(bl.offset) - static_cast<std::int64_t>(layout.vbptr_offset)});
                }
            }
            layout.vbtables.push_back(std::move(vbt));
        } else {
            // Inherited vbptr(s) from non-virtual bases.
            for (const auto& bl : layout.base_layouts) {
                if (!bl.is_virtual && bl.vbptr_offset.has_value()) {
                    VBTableLayout vbt;
                    vbt.owner_subobject_name = bl.base_name;
                    vbt.vbtable_symbol = mangler.mangle_vbtable(record, {bl.base_name});
                    vbt.vbptr_offset_in_object = *bl.vbptr_offset;
                    vbt.entries.push_back(VBTableEntry{
                        bl.base_name,
                        static_cast<std::int64_t>(bl.offset) - static_cast<std::int64_t>(*bl.vbptr_offset)});
                    for (const auto& vbl : layout.base_layouts) {
                        if (vbl.is_virtual) {
                            vbt.entries.push_back(VBTableEntry{
                                vbl.base_name,
                                static_cast<std::int64_t>(vbl.offset) - static_cast<std::int64_t>(*bl.vbptr_offset)});
                        }
                    }
                    layout.vbtables.push_back(std::move(vbt));
                }
            }
        }
    }

    if (layout.has_vptr || record.is_polymorphic()) {
        populate_vtables(record, layout, layout_kind, data_model);
    }

    return layout;
}

ClassLayout compute_class_layout(const RecordDecl& record, TargetAbi target) {
    return compute_class_layout(record, layout_kind_for(target), data_model_for(target));
}

RttiLayout compute_rtti_layout(
    const RecordDecl& record,
    LayoutKind layout_kind,
    DataModel data_model) {
    RttiLayout rtti;
    rtti.layout_kind = layout_kind;

    if (layout_kind == LayoutKind::Msvc) {
        MsvcMangler mangler;
        const auto ptr = retain_record_ptr(record);
        const Type rec_type = Type::record(ptr);
        rtti.rtti_symbol = mangler.mangle_rtti_type_descriptor(record);
        rtti.name_symbol = rtti.rtti_symbol;
        rtti.name_string = mangler.mangle_rtti_name_string(rec_type);
        rtti.typeinfo_vtable_symbol = "??_7type_info@@6B@";
        // MSVC RTTITypeDescriptor = { void* pVFTable; void* spare; char name[]; }
        rtti.size = align_up(16 + rtti.name_string.size() + 1, kPointerAlign);
        rtti.alignment = kPointerAlign;
        rtti.msvc_base_array_symbol = mangler.mangle_rtti_base_class_array(record);
        rtti.msvc_hierarchy_symbol = mangler.mangle_rtti_class_hierarchy(record);
        const ClassLayout cl = compute_class_layout(record, layout_kind, data_model);
        rtti.msvc_locator_symbol = cl.vtable.has_vtable
                                       ? cl.vtable.rtti_symbol
                                       : mangler.mangle_rtti_locator(record);
        rtti.msvc_locator_size = 24;
        rtti.msvc_locator_alignment = 4;
        return rtti;
    }

    ItaniumMangler mangler(data_model);
    rtti.rtti_symbol = mangler.mangle_typeinfo(record);
    rtti.name_symbol = mangler.mangle_typeinfo_name(record);
    const auto ptr = retain_record_ptr(record);
    rtti.name_string = mangler.mangle_rtti_name_string(Type::record(ptr));
    rtti.alignment = kPointerAlign;

    const auto bases = record.effective_bases();
    if (bases.empty()) {
        rtti.itanium_kind = ItaniumRttiKind::ClassTypeInfo;
        rtti.typeinfo_vtable_symbol = "_ZTVN10__cxxabiv117__class_type_infoE";
        rtti.size = 16;
        return rtti;
    }

    if (bases.size() == 1 && !bases[0].is_virtual && bases[0].access == AccessSpecifier::Public) {
        rtti.itanium_kind = ItaniumRttiKind::SiClassTypeInfo;
        rtti.typeinfo_vtable_symbol = "_ZTVN10__cxxabiv120__si_class_type_infoE";
        rtti.single_base_rtti_symbol = mangler.mangle_typeinfo(*bases[0].base);
        rtti.size = 24;
        return rtti;
    }

    rtti.itanium_kind = ItaniumRttiKind::VmiClassTypeInfo;
    rtti.typeinfo_vtable_symbol = "_ZTVN10__cxxabiv121__vmi_class_type_infoE";

    std::unordered_map<std::string, int> nv_counts;
    std::unordered_set<std::string> v_seen;
    collect_all_ancestors_count(record, nv_counts, v_seen);

    bool has_non_diamond_repeat = false;
    bool has_diamond = false;
    for (const auto& [k, cnt] : nv_counts) {
        if (cnt > 1) {
            has_non_diamond_repeat = true;
        }
    }
    // Check if any virtual base is reachable via > 1 inheritance path.
    std::unordered_map<std::string, int> vbase_reach_count;
    for (const auto& bs : bases) {
        if (!bs.base) {
            continue;
        }
        if (bs.is_virtual) {
            vbase_reach_count[nominal_key(*bs.base)]++;
        } else {
            std::vector<std::shared_ptr<const RecordDecl>> sub_vbases;
            std::unordered_set<std::string> sub_seen;
            collect_virtual_bases_dfs(*bs.base, sub_vbases, sub_seen);
            for (const auto& svb : sub_vbases) {
                vbase_reach_count[nominal_key(*svb)]++;
            }
        }
    }
    for (const auto& [k, cnt] : vbase_reach_count) {
        if (cnt > 1) {
            has_diamond = true;
        }
    }
    if (has_non_diamond_repeat) {
        rtti.vmi_flags |= 0x1u;
    }
    if (has_diamond) {
        rtti.vmi_flags |= 0x2u;
    }

    const ClassLayout cl = compute_class_layout(record, layout_kind, data_model);
    std::size_t vbase_idx = 0;
    for (const auto& bs : bases) {
        if (!bs.base) {
            continue;
        }
        ItaniumVmiBaseInfo bi;
        bi.base_name = bs.base->name;
        bi.base_rtti_symbol = mangler.mangle_typeinfo(*bs.base);
        bi.is_virtual = bs.is_virtual;
        bi.is_public = (bs.access == AccessSpecifier::Public);

        std::int64_t off_val = 0;
        if (bs.is_virtual) {
            // Virtual base offset slot sits in primary vtable prefix before address point.
            const std::size_t num_vb = cl.vtable.vbase_offsets.size();
            const std::size_t idx_from_vptr = 2 + (num_vb > vbase_idx ? (num_vb - 1 - vbase_idx) : 0);
            off_val = -static_cast<std::int64_t>((idx_from_vptr + 1) * kPointerSize);
            ++vbase_idx;
        } else {
            for (const auto& bl : cl.base_layouts) {
                if (!bl.is_virtual && bl.base_decl && bl.base_decl->same_nominal_identity(*bs.base)) {
                    off_val = static_cast<std::int64_t>(bl.offset);
                    break;
                }
            }
        }
        bi.offset_or_vbase_vtable_offset = off_val;
        const std::int64_t flags = (bi.is_virtual ? 0x1 : 0) | (bi.is_public ? 0x2 : 0);
        bi.offset_flags = (off_val * 256) + flags;
        rtti.vmi_bases.push_back(std::move(bi));
    }

    rtti.size = 24 + rtti.vmi_bases.size() * 16;
    return rtti;
}

RttiLayout compute_rtti_layout(
    const Type& type,
    LayoutKind layout_kind,
    DataModel data_model) {
    if (const auto rec = type.as_record()) {
        return compute_rtti_layout(*rec, layout_kind, data_model);
    }
    RttiLayout rtti;
    rtti.layout_kind = layout_kind;
    if (layout_kind == LayoutKind::Msvc) {
        MsvcMangler mangler;
        rtti.rtti_symbol = mangler.mangle_rtti_type_descriptor(type);
        rtti.name_symbol = rtti.rtti_symbol;
        rtti.name_string = mangler.mangle_rtti_name_string(type);
        rtti.typeinfo_vtable_symbol = "??_7type_info@@6B@";
        rtti.size = align_up(16 + rtti.name_string.size() + 1, kPointerAlign);
        rtti.alignment = kPointerAlign;
        return rtti;
    }

    ItaniumMangler mangler(data_model);
    rtti.rtti_symbol = mangler.mangle_typeinfo(type);
    rtti.name_symbol = mangler.mangle_typeinfo_name(type);
    rtti.name_string = mangler.mangle_rtti_name_string(type);
    rtti.alignment = kPointerAlign;
    if (type.is_pointer()) {
        rtti.itanium_kind = ItaniumRttiKind::Pointer;
        rtti.typeinfo_vtable_symbol = "_ZTVN10__cxxabiv119__pointer_type_infoE";
        rtti.single_base_rtti_symbol = mangler.mangle_typeinfo(type.pointee().unqualified());
        rtti.size = 32; // { vptr, __type_name, __flags, __pointee }
    } else {
        rtti.itanium_kind = ItaniumRttiKind::FundamentalOrOther;
        rtti.typeinfo_vtable_symbol = "_ZTVN10__cxxabiv123__fundamental_type_infoE";
        rtti.size = 16;
    }
    return rtti;
}

RttiLayout compute_rtti_layout(const RecordDecl& record, TargetAbi target) {
    return compute_rtti_layout(record, layout_kind_for(target), data_model_for(target));
}

} // namespace cppabi
