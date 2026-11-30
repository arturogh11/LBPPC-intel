# SPDX-License-Identifier: GPL-3.0-or-later
"""The launcher's lbppc.ini switches outside the Game page's list (merge M-R11): which page shows each one, with the
in-game menu's own name for it (gpu/shim/bbport_overlay.cpp), so the same feature has the same name in both places and
both read and write the same lbppc.ini line. The game reads the file at start; the menu (Insert) changes it live and
saves it when it closes.

Pages (the plan in docs/merge/G1-NOTES.md, M-R11): Game (folder, the eight settings, Online), Controls (controllers,
then the button list), Extras (counter, recording and reports, the game's extras), Debug (diagnostics only).
Every lbppc.ini key the menu has a row for is here, or in IN_GAME_ONLY with the reason (tests/test_launcher_options.py).
"""

try:
    from i18n import N_
except ImportError:  # the tests import this file on its own
    def N_(text):
        return text

# (key, menu name, default). The Counter panel: the items most players want; MORE one click deeper (the panel's
# "More counter items" link).
COUNTER_MAIN = [('show_fps', N_('FPS'), False), ('show_frame_times', N_('Frame times'), False),
                ('show_fps_graph', N_('Frame time graph'), False), ('show_gpu', N_('GPU usage'), False),
                ('show_cpu', N_('CPU usage'), False), ('show_ram', N_('RAM usage'), False)]
COUNTER_MORE = [('show_latency', N_('Render latency'), False), ('show_vram', N_('VRAM'), False),
                ('show_vram_driver', N_('VRAM (driver)'), False), ('show_gpu_3d', N_('GPU 3D engine'), False),
                ('show_upscaling', N_('Upscaler'), False), ('show_ram_total', N_("PC's total RAM"), False),
                ('graph_game_frames', N_("Graph the game's own frames"), True),
                ('counter_colors', N_('Colour-coded values'), True)]

# The Extras page's "Recording and reports" panel: two columns, each (key, menu name, default), and its hint.
RECORDING = [('recording', N_('Video recording (F9)'), False),
             ('record_generated', N_("Frame generation's frames too"), False)]
RECORDING_HINT = N_('Ticking only turns the F9 key on. Videos are saved in LBPPC\'s user folder.')
REPORTS = [('bug_report', N_('F12 saves a bug report'), False),
           ('report_picture', N_('Picture of the game in the report'), False)]
REPORTS_HINT = N_('Saved on this PC; nothing is sent. The picture shows what is on screen.')
# The Extras page's "Menus and trophies" panel: switches (with a hint or None), and the menu look (lbppc.ini menu_style,
# the menu's order).
GAME_EXTRAS = [('trophies', N_('Trophies'), True),
               ('save_chooser', N_('Save list with pictures'), False),
               ('mute_unfocused', N_('Mute when the game is in the background'), False)]
GAME_EXTRAS_HINTS = {'save_chooser': N_('A list to pick from when the game asks which save to use.')}
MENU_LOOKS = [N_('LBPPC'), N_('LittleBigPlanet 3 PC (dark)'), N_('LittleBigPlanet 3 PC (craft)'),
              N_('LittleBigPlanet 3 PC (sidebar)')]

# The Controls page's "Controllers" panel.
CONTROLS = [('pad_background', N_('Controllers work while the game is in the background'), True),
            ('mouse_create', N_('Mouse in Create mode'), False)]
GYRO_RANGE = (0.25, 4.0)  # the slider (log scale); the menu also allows 0 (motion off)
# Players on this PC (#45): lbppc.ini local_players, 1..4 (scripts/local_players_env.py -> LBPPC_LOCAL_PLAYERS,
# src/runtime_pad.c MAX_PLAYERS 4). Read at the game's start; the menu's Players page shows it and has no row for it.
LOCAL_PLAYERS_KEY = 'local_players'
LOCAL_PLAYERS = ['1', '2', '3', '4']
LOCAL_PLAYERS_HINTS = {
    1: N_('Each player\'s controller and the button details: in the game, Insert > Controls.'),
    2: N_('Each further controller is another player (player 1 keeps the keyboard and mouse); Insert > Players '
          'picks who has which. Not tested online yet. Used at the next start.'),
}

# Discord, on the Online panel: one choice for the two ways (the launcher's status, or the game's own with the place;
# never both, they would fight over the profile). discord_in_game is the game's lbppc.ini key.
DISCORD = [(N_('Off'), 'off'), (N_('Playing LittleBigPlanet 3'), 'launcher'),
           (N_('Playing + where I am (pod, level, Create)'), 'game')]

# The Debug page: diagnostics that are lbppc.ini lines.
DEBUG = [('effect_capture', N_('Effect capture (F10)'), False,
          N_('F10 writes the next frames\' draw lists and timings under user/captures, for a bug report.'))]

# Keys with a menu row and no launcher control, and why (shown nowhere; the test reads it).
IN_GAME_ONLY = {
    'mouse_create_buttons': 'a detail of Mouse in Create mode (Insert > Controls)',
    'mouse_create_menus': 'a detail of Mouse in Create mode',
    'mouse_create_speed': 'a detail of Mouse in Create mode',
    'overlay_corner': "the counter's look (Insert > Counter > Appearance)",
    'overlay_scale': "the counter's look", 'overlay_opacity': "the counter's look",
    'overlay_layout': "the counter's look",
    'keyboard_player': 'only matters with several local players (a test switch)',
    'player1_pad': 'needs the connected controllers (Insert > Players)', 'player2_pad': 'as player1_pad',
    'player3_pad': 'as player1_pad', 'player4_pad': 'as player1_pad',
    'menu_tab': 'the menu\'s last page, not a setting',
    'bloom': 'a picture switch next to the upscaler (Insert > Picture)',
    'async_shaders': 'LittleBigPlanet 3 PC\'s compiler switch; the Debug page has Background shader builds',
    'dlss_model': 'a DLSS detail (Insert > Picture)',
}


def launcher_keys():
    """Every lbppc.ini key a launcher control writes (outside the Game page's list: frame_gen, frame_rate_limit)."""
    keys = {key for key, _name, _on in COUNTER_MAIN + COUNTER_MORE + RECORDING + REPORTS + GAME_EXTRAS + CONTROLS}
    keys |= {key for key, _name, _on, _hint in DEBUG}
    return keys | {'menu_style', 'gyro_sensitivity', 'discord_in_game', 'frame_gen', 'frame_rate_limit',
                   LOCAL_PLAYERS_KEY}
