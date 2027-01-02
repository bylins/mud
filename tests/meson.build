message('Seting up tests...')

test_sources = files(
    'main.cpp',
    'vedun.enum_names.cpp',
    'vedun.dom.cpp',
    'vedun.enum_registry.cpp',
    'vedun.scheme.cpp',
    'vedun.datanode_mutation.cpp',
    'vedun.element_find.cpp',
    'vedun.value_check.cpp',
    'vedun.help.cpp',
    'vedun.estimate.cpp',
    'msg_container.cdata.cpp',
    'guilds.loader.cpp',
    'feats.conditions.cpp',
    'feats.categories.cpp',
    'feats.timer.cpp',
    'feats.toggles.cpp',
    'piety.rules.cpp',
    'remort.cfg.cpp',
    'skill.wisdom_cap.cpp',
    'skill_cap.cfg.cpp',
    'skills.flags.cpp',
    'spell.action_choice.cpp',
    'bearer_death.cpp',
    'magus_veil.cpp',
    'nav_veil.rounds.cpp',
    'interpreter.command_shadowing.cpp',
    'socials.loader.cpp',
    'subcmd_resolver.cpp',
    'spell_wear_off_msg.wrapper.cpp',
    'blocking.queue.cpp',
    'boards.changelog.cpp',
    'boards.news.cpp',
    'bone_levy.refresh.cpp',
    'experience.remort_rework.cpp',
    'boards.encoding.cpp',
    'msdp.actions.cpp',
    'msdp.parser.cpp',
    'msdp.builder.cpp',
    'msdp.targets.cpp',
    'msdp.object_targets.cpp',
    'char.affects.cpp',
    'glory.const.cpp',
    'saving.item_diminishing.cpp',
    'mobact.great_helper.cpp',
    'dg.field_call_statement.cpp',
    'dispellable.affects.cpp',
    'unaffect.cast.cpp',
    'affect.flag.planes.cpp',
    'affect.duration.cpp',
    'appear.equipment.stealth.cpp',
    'fight.switch_on_leave.cpp',
    'fight.keep_queued_cast.cpp',
    'room_capacity.cpp',
    'olc.medit_ability_preview.cpp',
    'register.by_email.cpp',
    'charm.bond.extend.cpp',
    'char.offline_timer.cpp',
    'state_manager.cpp',
    'saved_file.cpp',
    'dot.death.credit.cpp',
    'affects.loader.cpp',
    'animate_dead.grants.cpp',
    'random.noise.cpp',
    'potion.duration.cpp',
    'char.leaders.cpp',
    'char.morph.copy.cpp',
    'obj.copy.cpp',
    'obj.liquid_core.cpp',
    'obj.poison_key.cpp',
    'obj.values_layout.cpp',
    'olc.obj_values.cpp',
    'player_items.conversion.cpp',
    'liquid.name_roundtrip.cpp',
    'spell_item_convert.cpp',
    'password.encoding.cpp',
    'act.makefood.cpp',
    'charmice.damroll.cpp',
    'resist.cap.cpp',
    'sight.shield_tags.cpp',
    'currencies.money_object.cpp',
    'utils.run_script.cpp',
    'currencies.name_with_amount.cpp',
    'obj_save.buf_lines.cpp',
    'obj_save.damage_gems.cpp',
    'currencies.clan_tax.cpp',
    'currencies.transfer_tax.cpp',
    'spells.stage_flags_check.cpp',
    'crit_hit_damage.cpp',
    'luck_contest.cpp',
    'dg_affect_flags.cpp',
    'firstaid.cure_target.cpp',
    'shop.sale_price.cpp',
    'inventory.auto_bag.cpp',
    'inventory.drop.cpp',
    'slight_defence.damage.cpp',
    'damage_percent.cpp',
    'utils.editor.cpp',
    'utils.string.cpp',
    'utils.parse.search_block_by_words.cpp',
    'utils.encoding.cpp',
    'accounts.storage.cpp',
    'translit_koi8.cpp',
    'parser_wrapper.encoding.cpp',
    'parser_wrapper.comments.cpp',
    'alias.encoding.cpp',
    'state_manager.encoding.cpp',
    'legacy_files.cpp',
    'utf8.cpp',
    'native_text.cpp',
    'text_semantics.cpp',
    'fight.penalties.cpp',
    'group_formation.cpp',
    'ability_chance.cpp',
    'bonus.command.parser.cpp',
    'quested.cpp',
    'top.chart.gods.cpp',
    'mob.flag.great.helper.cpp',
    'char.extra.flag.names.cpp',
    'feat.inborn_skill_base.cpp',
    'mob.give.intercept.cpp',
    'target_resolver.pet_master.cpp',
    'weapon.class.cpp',
    'sprintbitwd.cpp',
    'random_trigger_mobs.cpp',
    'triggers.list.cpp',
    'fight_otrigger_return_codes.cpp',
    'compact.trie.cpp',
    'compact.trie.iterators.cpp',
    'yaml.save.encoding.cpp',
    'yaml_scalar_safe_emitter.cpp',
    'compact.trie.prefixes.cpp',
    'thread_pool.cpp',
    'world_data_source_manager.cpp',
    'bitset_flags.cpp',
    'extra_description.cpp',
    'status.command.cpp',
    'filter.affect_name.cpp',
    'trigger_indenter.cpp',
    'trigger_script_parser.cpp',
    'trigger_obj_load_index.cpp',
    'yaml_mob_saves_resistances.cpp',
    'world_checksum_serialization.cpp',
    'world_revision.cpp',
    'zone_autobalance.cpp',
    'world_objects.unique_id_index.cpp',
    'illumination.darkness_scope.cpp',
    'dg_string_matching.cpp',
    'dg_held_mob_command.cpp',
    'dg_apply_names.cpp',
    'affect_short_desc_lookup.cpp',
    'jewelry.effect_lookup.cpp',
    'dg_var_context.cpp',
    'dg_foreach.cpp',
    'privilege.duplicate_entry.cpp',
    'trigger_type_names.cpp',
    'lua.trigger.exec.cpp',
    'lua.trigger.mob_events.cpp',
    'lua.api.cpp',
    'lua.char_affects.cpp',
    'lua.char_fields.cpp',
    'lua.zones_rooms_roles.cpp',
    'naws.parse.cpp',
    'output.pass.cpp',
    'yaml_error_context.cpp',
    'map.sign.cpp',
    'mob_classes.loader.cpp',
    'mob_classes.recalc.cpp',
    'heal_efficiency.cpp',
    'mob_limits.cpp',
    'world_load_order.cpp',
    'obj_decay_manager.cpp',
    # char.utilities.cpp removed: test_utils::CharacterBuilder is now an
    # alias for simulator::CharacterBuilder (char.utilities.hpp is a shim);
    # the implementation is compiled below as
    # ../src/simulator/character_builder.cpp.
    'exit_is_empty.cpp',
    'msg_container.cpp',
    'spell_messages.cpp',
    'common_messages.cpp',
    'communication.mob_channel.cpp',
    'skill_messages.cpp',
    'fight_messages.cpp',
    'file_crc.cpp',
    'buffered_file_writer.cpp',
    'where.format.cpp',
    'who.short_format.cpp',
    # Balance simulator (issue #2967)
    'random.seed.cpp',
    'file_event_sink.cpp',
    'event_sink_global.cpp',
    'character_builder.cpp',
    # CharacterBuilder simulator source compiled straight into the test
    # binary (it is not in circle_lib -- it is part of mud-sim).
    '../src/simulator/character_builder.cpp',
    'msdp.books.cpp',
)

# output.tail.cpp говорит с настоящим сокетом через socketpair(2) и <sys/socket.h>; в
# Windows-сборках (MSVC, Clang, MinGW) этого нет, и проверять там нечего -- сервер под
# нативной Windows не поднимается. Cygwin meson считает отдельной системой, и там всё есть.
if host_machine.system() != 'windows'
    test_sources += files('output.tail.cpp')
endif

# Admin API sources are built only with -Dadmin_api=true.
if admin_api_opt
    test_sources += files('admin_api.zone_cmd_trigger.cpp')
    test_sources += files('admin_api.obj_values.cpp')
endif

# scenario_loader parses YAML -- test + source only when yaml is enabled.
if yaml_opt != 'disabled'
    test_sources += files(
        'scenario_loader.cpp',
        '../src/simulator/scenario_loader.cpp',
    )
endif

fs = import('fs')

files_to_copy = [
    ['../lib.template/cfg/mechanics/group_exp_handicap.xml', 'cfg/mechanics/group_exp_handicap.xml'],
    ['../lib.template/cfg/feats.xml', 'cfg/feats.xml'],
    ['../lib.template/cfg/skills.xml', 'cfg/skills.xml'],
    ['../lib.template/cfg/spells.xml', 'cfg/spells.xml'],
    ['../lib.template/cfg/mechanics/piety.xml', 'cfg/mechanics/piety.xml'],
    ['../lib.template/cfg/economics/currencies.xml', 'cfg/economics/currencies.xml'],
    ['../lib.template/cfg/remort.xml', 'cfg/remort.xml'],
    ['../lib.template/cfg/affects/affects.xml', 'cfg/affects/affects.xml'],
    ['../lib.template/cfg/mob_classes.xml', 'cfg/mob_classes.xml'],
    ['../lib.template/cfg/classes/pc_classes.xml', 'cfg/classes/pc_classes.xml'],
    ['../lib.template/cfg/classes/pc_assasine.xml', 'cfg/classes/pc_assasine.xml'],
    ['../lib.template/cfg/classes/pc_charmer.xml', 'cfg/classes/pc_charmer.xml'],
    ['../lib.template/cfg/classes/pc_conjurer.xml', 'cfg/classes/pc_conjurer.xml'],
    ['../lib.template/cfg/classes/pc_guard.xml', 'cfg/classes/pc_guard.xml'],
    ['../lib.template/cfg/classes/pc_magus.xml', 'cfg/classes/pc_magus.xml'],
    ['../lib.template/cfg/classes/pc_merchant.xml', 'cfg/classes/pc_merchant.xml'],
    ['../lib.template/cfg/classes/pc_necromancer.xml', 'cfg/classes/pc_necromancer.xml'],
    ['../lib.template/cfg/classes/pc_paladine.xml', 'cfg/classes/pc_paladine.xml'],
    ['../lib.template/cfg/classes/pc_ranger.xml', 'cfg/classes/pc_ranger.xml'],
    ['../lib.template/cfg/classes/pc_sorcerer.xml', 'cfg/classes/pc_sorcerer.xml'],
    ['../lib.template/cfg/classes/pc_thief.xml', 'cfg/classes/pc_thief.xml'],
    ['../lib.template/cfg/classes/pc_vigilant.xml', 'cfg/classes/pc_vigilant.xml'],
    ['../lib.template/cfg/classes/pc_warrior.xml', 'cfg/classes/pc_warrior.xml'],
    ['../lib.template/cfg/classes/pc_wizard.xml', 'cfg/classes/pc_wizard.xml'],
    ['../lib.template/cfg/messages/ru/common_msg.xml', 'cfg/messages/ru/common_msg.xml'],
    ['../lib.template/cfg/messages/ru/affect_msg.xml', 'cfg/messages/ru/affect_msg.xml'],
    ['../lib.template/cfg/messages/ru/room_affect_msg.xml', 'cfg/messages/ru/room_affect_msg.xml'],
    ['data/boards/changelog.sample',  'data/boards/changelog.sample'],
    ['data/boards/news.sample',       'data/boards/news.sample'],
    ['data/mob_classes/test_initial.xml', 'data/mob_classes/test_initial.xml'],
    ['data/mob_classes/test_updated.xml', 'data/mob_classes/test_updated.xml'],
    ['data/mob_classes/test_missing_sections.xml', 'data/mob_classes/test_missing_sections.xml'],
    ['data/mob_classes/test_over_limits.xml', 'data/mob_classes/test_over_limits.xml'],
    ['data/mob_classes/test_breath_dice.xml', 'data/mob_classes/test_breath_dice.xml'],
    ['data/mob_classes/test_heal_efficiency.xml', 'data/mob_classes/test_heal_efficiency.xml'],
    ['data/mob_classes/test_role_order.xml', 'data/mob_classes/test_role_order.xml'],
    ['data/mob_classes/test_cleaning_rules.xml', 'data/mob_classes/test_cleaning_rules.xml'],
    ['data/mob_classes/test_exp_difficulty.xml', 'data/mob_classes/test_exp_difficulty.xml'],
    ['data/mob_classes/test_old_global_vars.xml', 'data/mob_classes/test_old_global_vars.xml'],
    ['data/mob_classes/test_fallback_class.xml', 'data/mob_classes/test_fallback_class.xml'],
    ['data/mob_classes/test_autobalance.xml', 'data/mob_classes/test_autobalance.xml'],
    ['data/mob_classes/test_formula.xml', 'data/mob_classes/test_formula.xml'],
    ['data/mob_classes/test_old_param_format.xml', 'data/mob_classes/test_old_param_format.xml'],
    ['data/mob_classes/test_old_skill_format.xml', 'data/mob_classes/test_old_skill_format.xml'],
    ['data/mob_classes/test_old_other_skill.xml', 'data/mob_classes/test_old_other_skill.xml'],
    ['data/mob_classes/test_old_other_spell.xml', 'data/mob_classes/test_old_other_spell.xml'],
    ['data/mob_classes/test_base_stats.xml', 'data/mob_classes/test_base_stats.xml'],
    ['data/mob_classes/test_skills.xml', 'data/mob_classes/test_skills.xml'],
    ['data/mob_classes/test_regular_zone_groups.xml', 'data/mob_classes/test_regular_zone_groups.xml'],
    ['data/mob_classes/test_old_npc_resist.xml', 'data/mob_classes/test_old_npc_resist.xml'],
    ['data/mob_classes/test_old_global_names.xml', 'data/mob_classes/test_old_global_names.xml'],
    ['data/msg_container/test_messages.xml', 'data/msg_container/test_messages.xml'],
]

copied_targets = []
foreach pair : files_to_copy
    src_rel = pair[0]
    dst_rel = pair[1]    
    src_path = meson.current_source_dir() / src_rel
    
    full_dst = join_paths(meson.project_build_root(), dst_rel)
    stamp_name = dst_rel.underscorify() + '.copy_stamp'
    copied = custom_target(
        'copy_test_data_' + dst_rel.underscorify(),
        input: src_path,
        output: stamp_name,
        command: [py3, files('../tools/meson/copy_test_data.py'), '@INPUT@', full_dst, '@OUTPUT@'],
        build_by_default: true
    )
    copied_targets += copied
endforeach

test_compile_args = []
# Корень исходников: тесты берут из него словари мира (lib.template), не копируя их в каталог сборки.
test_compile_args += '-DBYLINS_SOURCE_ROOT="' + meson.project_source_root() + '"'
if host_machine.system() == 'windows'
    test_compile_args += '-DFMT_UNICODE=0'
endif
if get_option('b_coverage')
    test_compile_args += '-DENABLE_GCOV_FLUSH'
endif

test_exe = executable(
    'tests',
    test_sources,
    include_directories: include_directories('.'),
    dependencies: [circle_dep, gtest_dep, threads_dep],
    cpp_args: test_compile_args + (host_machine.system() != 'windows' ? ['-Wno-conversion-null', '-Wno-sign-compare'] : []),
    override_options: profile_target_opts
)

test('bylins_tests_suite',
     test_exe,
     protocol: 'gtest',
     timeout: 180,
     verbose: true,
     depends: copied_targets,
     workdir: meson.project_build_root()
)
