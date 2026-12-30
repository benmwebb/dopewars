"""The GUI client's New Game dialog: its tabs, the name it asks for,
antique mode, connecting to a server by name, from the metaserver's
list, and through a SOCKS5 proxy. Needs a build with
--enable-test-hooks, and a display."""

import pytest

from fakeserver import FakeMetaServer
from guiclient import walk
from test_gui import in_game, stat

NO_NAME = "You can't start the game without giving a name first!"
WAITING = 'Status: Waiting for user input'


def open_new_game(c):
    c.click('New Game...')
    return c.wait_for_window('New Game')


def current_tab(screen):
    notebook = screen.widget('game-type')
    return notebook['tabs'][notebook['selected'][0]]


def status(screen):
    return screen.widget('status')['text']


def meta_config(meta):
    return 'MetaServer.URL = "%s"\n' % meta.url


def button_sensitive(screen, name):
    return not screen.widget(name).get('insensitive')


def test_tabs(gui_client):
    c = gui_client(None)
    screen = open_new_game(c)
    assert screen.widget('game-type')['tabs'] == [
        'Server', 'Single player', 'Metaserver']
    # The default server is "localhost", so the Server tab is shown
    assert current_tab(screen) == 'Server'
    assert screen.widget('name')['text'] == 'Alice'
    assert screen.widget('hostname')['text'] == 'localhost'
    assert screen.widget('port')['text'] == '7902'
    assert status(screen) == WAITING
    # (Widgets on other tabs aren't shown, so aren't in the dump)
    assert not screen.widget('antique')
    assert not screen.widget('metaserver')
    c.select('game-type', 'Single player')
    screen = c.wait_for(lambda s: s.widget('antique'))
    assert not screen.widget('hostname')
    assert not screen.widget('antique')['active']
    # Nothing is fetched from the metaserver until asked
    c.select('game-type', 'Metaserver')
    screen = c.wait_for(lambda s: s.widget('metaserver'))
    assert screen.rows('metaserver') == []
    assert not button_sensitive(screen, 'metaserver-connect')
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


@pytest.mark.parametrize('tab', ['Single player', 'Metaserver', 'Server'])
def test_remembers_tab(gui_client, tab):
    """The dialog opens at the tab last used"""
    c = gui_client(None)
    open_new_game(c)
    c.select('game-type', 'Single player')
    c.select('game-type', tab)
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    screen = open_new_game(c)
    assert current_tab(screen) == tab
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def test_remembers_tab_after_game(gui_client):
    c = gui_client(None, config='NumTurns = 1\n')
    open_new_game(c)
    c.select('game-type', 'Single player')
    c.click('Start single-player game')
    c.wait_for(in_game)
    c.click('Jet!')
    c.wait_for_window('Jet to location')
    c.click('2. Ghetto')
    c.wait_for_high_scores()
    c.click('High Scores|Close')
    c.wait_for(lambda s: s.titles == ['dopewars']
               and s.contains('New Game...'))
    screen = open_new_game(c)
    assert current_tab(screen) == 'Single player'
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


@pytest.mark.parametrize('server,tab,hostname', [
    ('(Single)', 'Single player', 'localhost'),
    ('(Prompt)', 'Server', 'localhost'),
    ('example.com', 'Server', 'example.com'),
])
def test_server_name(gui_client, server, tab, hostname):
    """The server given with -o picks the tab, and fills in the host"""
    c = gui_client(None, args=['-o', server, '-p', '1234'])
    screen = open_new_game(c)
    assert current_tab(screen) == tab
    c.select('game-type', 'Server')
    screen = c.wait_for(lambda s: s.widget('hostname'))
    assert screen.widget('hostname')['text'] == hostname
    assert screen.widget('port')['text'] == '1234'
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def warn_no_name(c, button):
    """Clear the name, press `button`, and check that the game doesn't
    start"""
    c.set_text('name', '')
    c.click(button)
    screen = c.wait_for(NO_NAME)
    c.click('OK')
    screen = c.wait_for(lambda s: not s.contains(NO_NAME))
    assert screen.window('New Game')
    assert not in_game(screen)
    return screen


def test_single_player_needs_name(gui_client):
    c = gui_client(None, config='Sanitized = TRUE\n')
    open_new_game(c)
    c.select('game-type', 'Single player')
    warn_no_name(c, 'Start single-player game')
    c.set_text('name', 'Bob')
    c.click('Start single-player game')
    c.wait_for(lambda s: in_game(s) and not s.window('New Game'))
    c.quit()


def test_server_needs_name(fake_server, gui_client):
    c = gui_client(None)
    open_new_game(c)
    c.set_text('hostname', '127.0.0.1')
    c.set_text('port', str(fake_server.port))
    screen = warn_no_name(c, 'connect')
    # No connection was attempted
    assert status(screen) == WAITING
    c.set_text('name', 'Bob')
    c.click('connect')
    assert fake_server.join() == 'Bob'
    c.wait_for(in_game)
    fake_server.end_game()
    c.dismiss_until(lambda s: s.window('High Scores'))
    c.click('High Scores|Close')
    c.quit()


def test_connect_to_typed_server(fake_server, gui_client):
    """The host and port typed in are used, not those from the command
    line"""
    c = gui_client(None)
    open_new_game(c)
    c.set_text('hostname', '127.0.0.1')
    c.set_text('port', str(fake_server.port))
    c.click('connect')
    fake_server.join()
    screen = c.wait_for(in_game)
    assert not screen.window('New Game')
    assert stat(screen, 'location') == 'Testville'
    fake_server.end_game()
    c.dismiss_until(lambda s: s.window('High Scores'))
    c.click('High Scores|Close')
    c.quit()


def test_connect_again_after_failure(fake_server, free_port_gui):
    """After a failed connection, another can be tried from the dialog"""
    c = free_port_gui
    open_new_game(c)
    c.click('connect')
    c.wait_for('Status: Could not connect (')
    c.set_text('port', str(fake_server.port))
    c.click('connect')
    fake_server.join()
    c.wait_for(in_game)
    fake_server.end_game()
    c.dismiss_until(lambda s: s.window('High Scores'))
    c.click('High Scores|Close')
    c.quit()


@pytest.fixture
def free_port_gui(gui_client):
    """A GUI client told to connect to a port where nothing listens"""
    from conftest import free_port
    return gui_client(free_port())


def jet_locations(c):
    """The locations offered in the Jet dialog, which is then closed"""
    c.click('Jet!')
    screen = c.wait_for_window('Jet to location')
    locations = [n['text'] for n in walk([screen.window('Jet to location')])
                 if n.get('text', '')[:1].isdigit()]
    c.close('Jet to location')
    c.wait_for(lambda s: not s.window('Jet to location'))
    return locations


def test_antique_mode(gui_client):
    c = gui_client(None, config='Sanitized = TRUE\n')
    open_new_game(c)
    c.select('game-type', 'Single player')
    c.wait_for(lambda s: s.widget('antique')
               and not s.widget('antique')['active'])
    c.click('antique')
    c.wait_for(lambda s: s.widget('antique')['active'])
    c.click('Start single-player game')
    screen = c.wait_for(in_game)
    # No bitches in antique mode, and only six places to go
    assert not screen.widget('bitches').get('text')
    assert len(jet_locations(c)) == 6
    c.quit()


def test_normal_mode(gui_client):
    """For comparison with test_antique_mode"""
    c = gui_client(None, config='Sanitized = TRUE\n')
    open_new_game(c)
    c.select('game-type', 'Single player')
    c.click('Start single-player game')
    screen = c.wait_for(in_game)
    assert screen.widget('bitches').get('text')
    assert len(jet_locations(c)) == 8
    c.quit()


def test_antique_from_command_line(gui_client):
    """-a ticks the antique mode box"""
    c = gui_client(None, args=['-a'])
    open_new_game(c)
    c.select('game-type', 'Single player')
    c.wait_for(lambda s: s.widget('antique') and s.widget('antique')['active'])
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


# The metaserver tab

META_SERVERS = [
    {'name': 'first.example', 'port': 1, 'players': 3, 'max': 10,
     'comment': 'The first server', 'version': '1.5.12'},
    {'name': 'second.example', 'port': 2, 'players': None,
     'comment': 'Number two'},
]


def refresh(c, meta):
    c.select('game-type', 'Metaserver')
    c.click('Refresh')
    c.wait_for('Status: Attempting to contact %s...' % meta.url)
    meta.answer()


def test_metaserver_list(fake_metaserver, fake_server, gui_client):
    meta = fake_metaserver(FakeMetaServer.server_list(META_SERVERS + [
        {'name': '127.0.0.1', 'port': fake_server.port, 'players': 0,
         'comment': 'The fake one'}]))
    c = gui_client(None, config=meta_config(meta))
    open_new_game(c)
    refresh(c, meta)
    screen = c.wait_for(lambda s: s.rows('metaserver'))
    assert meta.requests[0].startswith('/metaserver.php?output=text&getlist=')
    # (Rows show only text columns, so not the port)
    assert screen.rows('metaserver') == [
        ['first.example', '1.5.12', '3 of 10', 'The first server'],
        ['second.example', '1.6.2', 'Unknown', 'Number two'],
        ['127.0.0.1', '1.6.2', '0 of 20', 'The fake one'],
    ]
    assert status(screen) == WAITING
    # Connect can be pressed only once a server is chosen
    assert not button_sensitive(screen, 'metaserver-connect')
    c.select('metaserver', 'The fake one')
    c.wait_for(lambda s: button_sensitive(s, 'metaserver-connect'))
    c.click('metaserver-connect')
    fake_server.join()
    c.wait_for(lambda s: in_game(s) and not s.window('New Game'))
    fake_server.end_game()
    c.dismiss_until(lambda s: s.window('High Scores'))
    c.click('High Scores|Close')
    c.wait_for(lambda s: s.titles == ['dopewars'])

    # The list is kept for the next time the dialog is opened
    screen = open_new_game(c)
    assert current_tab(screen) == 'Metaserver'
    assert len(screen.rows('metaserver')) == 3
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def test_metaserver_from_start(fake_metaserver, gui_client):
    """A server name of "(MetaServer)" fetches the list straight away"""
    meta = fake_metaserver(FakeMetaServer.server_list(META_SERVERS))
    c = gui_client(None, config=meta_config(meta),
                   args=['-o', '(MetaServer)'])
    screen = open_new_game(c)
    assert current_tab(screen) == 'Metaserver'
    c.wait_for('Status: Attempting to contact %s...' % meta.url)
    meta.answer()
    screen = c.wait_for(lambda s: len(s.rows('metaserver')) == 2)
    assert status(screen) == WAITING
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


@pytest.mark.parametrize('reply,error', [
    ('Not a metaserver', 'Bad metaserver reply "Not a metaserver"'),
    ('FATAL ERROR: database down',
     'Internal metaserver error "database down"'),
])
def test_metaserver_error(fake_metaserver, gui_client, reply, error):
    meta = fake_metaserver(reply)
    c = gui_client(None, config=meta_config(meta))
    open_new_game(c)
    refresh(c, meta)
    screen = c.wait_for('Status: ERROR: ' + error)
    assert screen.rows('metaserver') == []
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def test_metaserver_unreachable(gui_client):
    # Nothing listens on port 1
    c = gui_client(None, config='MetaServer.URL = "http://127.0.0.1:1/"\n')
    open_new_game(c)
    c.select('game-type', 'Metaserver')
    c.click('Refresh')
    screen = c.wait_for(lambda s: status(s).startswith('Status: ERROR: '))
    assert screen.rows('metaserver') == []
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def test_close_while_fetching(fake_metaserver, gui_client):
    """Closing the dialog abandons the request to the metaserver"""
    meta = fake_metaserver(FakeMetaServer.server_list(META_SERVERS))
    c = gui_client(None, config=meta_config(meta))
    open_new_game(c)
    c.select('game-type', 'Metaserver')
    c.click('Refresh')
    # Close the dialog once the request has been made, but not answered
    meta.receive()
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    meta.send_reply()
    # The list arrives at no dialog, and isn't shown when it opens again
    screen = open_new_game(c)
    assert screen.rows('metaserver') == []
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


# Connecting through a SOCKS5 proxy

def socks_client(gui_client, socks, fake_server):
    config = ('Socks.Active = TRUE\nSocks.Name = "127.0.0.1"\n'
              'Socks.Port = %d\nSocks.Version = 5\n' % socks.port)
    c = gui_client(fake_server.port, config=config)
    open_new_game(c)
    c.click('connect')
    assert socks.greet(), ("client did not offer user name/password "
                           "authentication; it offered %r" % socks.methods)
    c.wait_for_window('SOCKS Authentication Required')
    return c


def test_socks_auth(fake_socks_server, fake_server, gui_client):
    socks = fake_socks_server
    c = socks_client(gui_client, socks, fake_server)
    screen = c.wait_for('Status: Authenticating with SOCKS server')
    c.set_text('socks-user', 'proxyuser')
    c.set_text('socks-password', 'secret')
    c.click('SOCKS Authentication Required|OK')
    socks.authenticate()
    assert (socks.user, socks.password) == ('proxyuser', 'secret')
    socks.connect(fake_server)
    assert (socks.host, socks.dest_port) == ('127.0.0.1', fake_server.port)
    fake_server.join()
    c.wait_for(lambda s: in_game(s) and not s.window('New Game'))
    fake_server.end_game()
    c.dismiss_until(lambda s: s.window('High Scores'))
    c.click('High Scores|Close')
    c.quit()


def test_socks_auth_cancel(fake_socks_server, fake_server, gui_client):
    c = socks_client(gui_client, fake_socks_server, fake_server)
    c.click('SOCKS Authentication Required|Cancel')
    screen = c.wait_for('Status: Could not connect (SOCKS authentication '
                        'canceled by user)')
    assert screen.window('New Game')
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()


def test_socks_auth_rejected(fake_socks_server, fake_server, gui_client):
    socks = fake_socks_server
    c = socks_client(gui_client, socks, fake_server)
    c.set_text('socks-user', 'proxyuser')
    c.set_text('socks-password', 'wrong')
    c.click('SOCKS Authentication Required|OK')
    socks.authenticate(accept=False)
    c.wait_for('Status: Could not connect (SOCKS authentication failed)')
    c.close('New Game')
    c.wait_for(lambda s: s.titles == ['dopewars'])
    c.quit()
