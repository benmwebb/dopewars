"""The GUI client's Options dialog (src/gui_client/optdialog.c), driven
through its test hook (see guiclient.py). Changes made in the dialog are
written to the local config file, which is in the client's working
directory (as dopewars_env() points XDG_STATE_HOME and XDG_CONFIG_HOME
there). Needs a build with --enable-test-hooks, and a display."""

import os

from conftest import IS_WINDOWS
from guiclient import walk

# Push buttons' types, in GTK+ and in the Win32 port
BUTTON_TYPES = ('GtkButton', 'button')

DEFAULT_LOCATIONS = ['Bronx', 'Ghetto', 'Central Park', 'Manhattan',
                     'Coney Island', 'Brooklyn', 'Queens', 'Staten Island']


def open_options(c, tab=None):
    """Open the Options dialog (at the given tab), and return the Screen"""
    c.wait_for_window('dopewars')
    c.menu('Game/Options...')
    c.wait_for_window('Options')
    if tab:
        c.select('options', tab)
    return c.dump()


def close_options(c, button):
    c.click('Options|' + button)
    return c.wait_for(lambda s: not s.window('Options'))


def config_file(c):
    """The local config file (see GetLocalConfigFile())"""
    if IS_WINDOWS:
        return os.path.join(c.workdir, 'dopewars', 'dopewars-config.txt')
    return os.path.join(c.workdir, 'dopewars')


def saved_config(c):
    """The lines written to the local config file, or None if there
    isn't one"""
    try:
        with open(config_file(c)) as fh:
            return [line.rstrip('\n') for line in fh]
    except FileNotFoundError:
        return None


def text(screen, name):
    return screen.widget(name)['text']


def active(screen, name):
    return screen.widget(name)['active']


def sensitive(screen, button):
    """True if the button with the given label in the Options window
    can be pressed"""
    for node in walk([screen.window('Options')]):
        if node['type'] in BUTTON_TYPES and node.get('text') == button:
            return not node.get('insensitive')
    raise AssertionError("no %s button on screen:\n%s" % (button, screen))


def selected(screen, name):
    """The text of the selected row of the named list, or None"""
    widget = screen.widget(name)
    if not widget['selected']:
        return None
    return widget['rows'][widget['selected'][0]][0]


def names(screen, name):
    return [row[0] for row in screen.rows(name)]


def test_shows_current_config(gui_client):
    c = gui_client(None, config='NumTurns = 12\nCurrency.Symbol = "EUR"\n'
                                'Currency.Prefix = FALSE\nSanitized = TRUE\n'
                                'StartCash = 1234\n')
    screen = open_options(c)
    assert screen.widget('options')['tabs'][:5] == [
        'General', 'Locations', 'Drugs', 'Guns', 'Cops']
    assert screen.widget('options')['tabs'][-1] == 'Sounds'
    assert text(screen, 'NumTurns') == '12'
    assert text(screen, 'StartCash') == '1234'
    assert text(screen, 'StartDebt') == '5500'
    assert text(screen, 'Currency.Symbol') == 'EUR'
    assert not active(screen, 'Currency.Prefix')
    assert active(screen, 'Sanitized')
    assert not active(screen, 'unicode')

    c.select('options', 'Locations')
    screen = c.dump()
    assert names(screen, 'Location') == DEFAULT_LOCATIONS
    assert selected(screen, 'Location') is None
    close_options(c, 'Cancel')
    c.quit()


def test_cancel_changes_nothing(gui_client):
    c = gui_client(None)
    open_options(c)
    c.set_text('StartCash', '9999')
    c.click('Sanitized')
    c.select('options', 'Locations')
    c.select('Location', 'Ghetto')
    c.set_text('Location.Name', 'Nowhere')
    close_options(c, 'Cancel')
    assert saved_config(c) is None

    # The dialog starts afresh next time
    screen = open_options(c)
    assert text(screen, 'StartCash') == '2000'
    assert not active(screen, 'Sanitized')
    c.select('options', 'Locations')
    assert names(c.dump(), 'Location') == DEFAULT_LOCATIONS
    close_options(c, 'Cancel')
    c.quit()


def test_ok_without_changes(gui_client):
    c = gui_client(None)
    open_options(c)
    close_options(c, 'OK')
    config = saved_config(c)
    # Just the header saying that the rest of the file is automatic, and
    # the setting from the -g config file (see GUIClient)
    assert config is not None
    assert [line for line in config if line and not line.startswith('#')] \
        == ['MetaServer.Active = FALSE']
    c.quit()


def test_save_general(gui_client):
    c = gui_client(None)
    open_options(c)
    c.set_text('NumTurns', '50')
    c.set_text('StartCash', '3000')
    c.set_text('StartDebt', '100')
    c.set_text('Currency.Symbol', 'EUR')
    c.click('Currency.Prefix')
    c.click('Sanitized')
    c.set_text('Names.Bitch', 'helper')
    c.set_text('Names.Bitches', 'helpers')
    close_options(c, 'OK')
    config = saved_config(c)
    for line in ['NumTurns = 50', 'StartCash = 3000', 'StartDebt = 100',
                 'Currency.Symbol = "EUR"', 'Currency.Prefix = FALSE',
                 'Sanitized = TRUE', 'Names.Bitch = "helper"',
                 'Names.Bitches = "helpers"']:
        assert line in config
    # Things that weren't changed aren't written
    assert not [line for line in config if line.startswith('Location')]

    # The dialog shows the new settings
    screen = open_options(c)
    assert text(screen, 'NumTurns') == '50'
    assert text(screen, 'Currency.Symbol') == 'EUR'
    assert not active(screen, 'Currency.Prefix')
    assert active(screen, 'Sanitized')
    close_options(c, 'Cancel')
    c.quit()


def test_settings_take_effect(gui_client):
    c = gui_client(None)
    open_options(c)
    c.set_text('StartCash', '4321')
    c.set_text('StartDebt', '0')
    c.select('options', 'Locations')
    c.select('Location', 'Bronx')
    c.set_text('Location.Name', 'Uptown')
    close_options(c, 'OK')
    # A zero price is written as "0", so the file can be read back
    assert 'StartDebt = 0' in saved_config(c)

    c.click('New Game...')
    c.select('game-type', 'Single player')
    c.click('Start single-player game')
    screen = c.wait_for(lambda s: s.widget('here') and s.rows('here'))
    assert screen.widget('cash')['text'] == '$4,321'
    assert screen.widget('debt')['text'] == '$0'
    assert screen.widget('location')['text'] == 'Uptown'
    c.quit()


def test_unicode_config_file(gui_client):
    c = gui_client(None)
    open_options(c)
    c.click('unicode')
    close_options(c, 'OK')
    assert 'encoding "UTF-8"' in saved_config(c)
    screen = open_options(c)
    assert active(screen, 'unicode')
    close_options(c, 'Cancel')
    c.quit()


def test_edit_list_entry(gui_client):
    c = gui_client(None)
    open_options(c, 'Locations')
    c.select('Location', 'Ghetto')
    screen = c.dump()
    assert text(screen, 'Location.Name') == 'Ghetto'
    assert text(screen, 'Location.PolicePresence') == '5'
    c.set_text('Location.Name', 'Projects')
    c.set_text('Location.PolicePresence', '42')

    # Moving to another row keeps the edits, and shows them in the list
    c.select('Location', 'Bronx')
    screen = c.dump()
    assert text(screen, 'Location.Name') == 'Bronx'
    assert names(screen, 'Location')[1] == 'Projects'
    c.select('Location', 'Projects')
    screen = c.dump()
    assert text(screen, 'Location.PolicePresence') == '42'

    # Edits to the row still selected when OK is pressed are kept too
    c.set_text('Location.MaxDrug', '11')
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'Location[2].Name = "Projects"' in config
    assert 'Location[2].PolicePresence = 42' in config
    assert 'Location[2].MaxDrug = 11' in config
    assert 'Location[1].Name = "Bronx"' in config
    c.quit()


def test_spin_button_limits(gui_client):
    """Police presence is a percentage, so is kept between 0 and 100"""
    c = gui_client(None)
    open_options(c, 'Locations')
    c.select('Location', 'Bronx')
    c.set_text('Location.PolicePresence', '150')
    assert text(c.dump(), 'Location.PolicePresence') == '100'
    c.select('Location', 'Ghetto')
    c.set_text('Location.PolicePresence', '-5')
    assert text(c.dump(), 'Location.PolicePresence') == '0'
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'Location[1].PolicePresence = 100' in config
    assert 'Location[2].PolicePresence = 0' in config
    c.quit()


def test_list_buttons_sensitivity(gui_client):
    c = gui_client(None)
    screen = open_options(c, 'Locations')
    # Nothing selected
    assert sensitive(screen, 'New')
    assert not sensitive(screen, 'Delete')
    assert not sensitive(screen, 'Up')
    assert not sensitive(screen, 'Down')

    c.select('Location', 'Bronx')
    screen = c.dump()
    assert sensitive(screen, 'Delete')
    assert not sensitive(screen, 'Up')
    assert sensitive(screen, 'Down')

    c.select('Location', 'Manhattan')
    screen = c.dump()
    assert sensitive(screen, 'Up')
    assert sensitive(screen, 'Down')

    c.select('Location', 'Staten Island')
    screen = c.dump()
    assert sensitive(screen, 'Up')
    assert not sensitive(screen, 'Down')
    close_options(c, 'Cancel')
    c.quit()


def test_cannot_delete_last_location(gui_client):
    """There must be at least one location"""
    c = gui_client(None, config='NumLocation = 1\n')
    open_options(c, 'Locations')
    c.select('Location', 'Bronx')
    screen = c.dump()
    assert names(screen, 'Location') == ['Bronx']
    assert not sensitive(screen, 'Delete')
    assert not sensitive(screen, 'Up')
    assert not sensitive(screen, 'Down')
    close_options(c, 'Cancel')
    c.quit()


def test_move_up_and_down(gui_client):
    c = gui_client(None)
    open_options(c, 'Locations')
    c.select('Location', 'Bronx')
    c.click('Down')
    screen = c.dump()
    assert names(screen, 'Location')[:3] == ['Ghetto', 'Bronx',
                                             'Central Park']
    assert selected(screen, 'Location') == 'Bronx'
    assert text(screen, 'Location.Name') == 'Bronx'
    assert sensitive(screen, 'Up')

    c.select('Location', 'Staten Island')
    c.click('Up')
    screen = c.dump()
    assert names(screen, 'Location')[-2:] == ['Staten Island', 'Queens']
    assert selected(screen, 'Location') == 'Staten Island'
    close_options(c, 'OK')

    # The other members of each location move with its name
    config = saved_config(c)
    assert 'Location[1].Name = "Ghetto"' in config
    assert 'Location[1].PolicePresence = 5' in config
    assert 'Location[2].Name = "Bronx"' in config
    assert 'Location[2].PolicePresence = 10' in config
    assert 'Location[7].Name = "Staten Island"' in config
    assert 'Location[8].Name = "Queens"' in config
    c.quit()


def test_new_location(gui_client):
    c = gui_client(None)
    open_options(c, 'Locations')
    c.click('New')
    screen = c.dump()
    assert names(screen, 'Location') == DEFAULT_LOCATIONS + ['New Location']
    assert selected(screen, 'Location') == 'New Location'
    assert text(screen, 'Location.Name') == 'New Location'
    assert not sensitive(screen, 'Down')
    c.set_text('Location.Name', 'Hoboken')
    c.set_text('Location.PolicePresence', '30')
    c.set_text('Location.MinDrug', '3')
    c.set_text('Location.MaxDrug', '6')
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'NumLocation = 9' in config
    assert 'Location[9].Name = "Hoboken"' in config
    assert 'Location[9].PolicePresence = 30' in config
    assert 'Location[9].MinDrug = 3' in config
    assert 'Location[9].MaxDrug = 6' in config

    screen = open_options(c, 'Locations')
    assert names(screen, 'Location')[-1] == 'Hoboken'
    close_options(c, 'Cancel')
    c.quit()


def test_delete_location(gui_client):
    c = gui_client(None)
    open_options(c, 'Locations')
    c.select('Location', 'Ghetto')
    c.click('Delete')
    screen = c.dump()
    expected = [n for n in DEFAULT_LOCATIONS if n != 'Ghetto']
    assert names(screen, 'Location') == expected
    # The next location is selected in its place
    assert selected(screen, 'Location') == 'Central Park'
    assert text(screen, 'Location.Name') == 'Central Park'

    # Deleting the last one leaves nothing selected
    c.select('Location', 'Staten Island')
    c.click('Delete')
    screen = c.dump()
    expected.remove('Staten Island')
    assert names(screen, 'Location') == expected
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'NumLocation = 6' in config
    assert 'Location[2].Name = "Central Park"' in config
    assert 'Location[2].PolicePresence = 15' in config
    assert not [line for line in config if line.startswith('Location[7]')]
    c.quit()


def test_drug_flags(gui_client):
    """Drugs have boolean members, shown as check buttons"""
    c = gui_client(None)
    open_options(c, 'Drugs')
    c.select('Drug', 'Acid')
    screen = c.dump()
    assert active(screen, 'Drug.Cheap')
    assert not active(screen, 'Drug.Expensive')
    c.click('Drug.Cheap')
    c.click('Drug.Expensive')
    c.set_text('Drug.MinPrice', '500')

    c.select('Drug', 'Cocaine')
    c.select('Drug', 'Acid')
    screen = c.dump()
    assert not active(screen, 'Drug.Cheap')
    assert active(screen, 'Drug.Expensive')
    assert text(screen, 'Drug.MinPrice') == '500'
    c.set_text('Drugs.ExpensiveStr1', 'Prices are crazy!')
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'Drug[1].Cheap = FALSE' in config
    assert 'Drug[1].Expensive = TRUE' in config
    assert 'Drug[1].MinPrice = 500' in config
    assert 'Drugs.ExpensiveStr1 = "Prices are crazy!"' in config
    c.quit()


def test_guns_and_cops(gui_client):
    c = gui_client(None)
    open_options(c, 'Guns')
    gun = names(c.dump(), 'Gun')[0]
    c.select('Gun', gun)
    c.set_text('Gun.Damage', '99')
    c.select('options', 'Cops')
    cop = names(c.dump(), 'Cop')[0]
    c.select('Cop', cop)
    c.set_text('Cop.DeputyName', 'goon')
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'Gun[1].Damage = 99' in config
    assert 'Cop[1].DeputyName = "goon"' in config
    c.quit()


def test_sounds(gui_client):
    c = gui_client(None)
    screen = open_options(c, 'Sounds')
    sounds = names(screen, 'sounds')
    assert 'Jet' in sounds and 'FightHit' in sounds
    # Each sound shows its own file (some have a default)
    c.select('sounds', 'Jet')
    c.set_text('sound-file', 'jet.wav')
    c.select('sounds', 'FightHit')
    assert text(c.dump(), 'sound-file') != 'jet.wav'
    c.set_text('sound-file', 'hit.wav')
    c.select('sounds', 'Jet')
    assert text(c.dump(), 'sound-file') == 'jet.wav'
    close_options(c, 'OK')
    config = saved_config(c)
    assert 'Sounds.Jet = "jet.wav"' in config
    assert 'Sounds.FightHit = "hit.wav"' in config
    assert not [line for line in config if line.startswith('Sounds.Flee ')]

    open_options(c, 'Sounds')
    c.select('sounds', 'FightHit')
    assert text(c.dump(), 'sound-file') == 'hit.wav'
    close_options(c, 'Cancel')
    c.quit()


def test_not_available_in_game(gui_client):
    c = gui_client(None)
    c.click('New Game...')
    c.select('game-type', 'Single player')
    c.click('Start single-player game')
    c.wait_for(lambda s: s.widget('here') and s.rows('here'))
    reply = c.command('menu', '<main>/Game/Options...')
    assert reply != 'ok'
    c.quit()
