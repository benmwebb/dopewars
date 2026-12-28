"""The curses client listing servers from a (fake) metaserver, and
connecting to one. Unix only (see terminal.py)."""

import pytest

from fakeserver import FakeMetaServer

SERVER_MENU = 'or P>lay single-player ?'
SERVER_PROMPT = 'S>elect this server...'


def meta_config(meta):
    return 'MetaServer.URL = "%s"\n' % meta.url


def test_list_and_select(fake_metaserver, fake_server, curses_client):
    meta = fake_metaserver(FakeMetaServer.server_list([
        {'name': 'first.example', 'port': 1, 'players': 3, 'max': 10,
         'comment': 'The first server', 'version': '1.5.12'},
        {'name': 'second.example', 'port': 2, 'players': None,
         'comment': 'Number two'},
        {'name': '127.0.0.1', 'port': fake_server.port, 'players': 0,
         'comment': 'The fake one'},
    ]))
    c = curses_client(None, config=meta_config(meta))
    c.start()
    c.wait_for_prompt(SERVER_MENU)
    c.send('L')
    meta.answer(c)
    c.wait_for_prompt(SERVER_PROMPT)
    assert meta.requests[0].startswith('/metaserver.php?output=text&getlist=')
    assert 'Server : first.example' in c.text
    assert 'Port   : 1' in c.text
    assert 'Version    : 1.5.12' in c.text
    assert 'Players: 3 (maximum 10)' in c.text
    assert 'Up since   : yesterday' in c.text
    assert 'Comment: The first server' in c.text

    c.send('N')
    c.wait_for('Server : second.example')
    assert 'Players: -unknown- (maximum 20)' in c.text
    # Previous, then previous again wraps around to the last server
    c.send('P')
    c.wait_for('Server : first.example')
    c.send('P')
    c.wait_for('Comment: The fake one')
    # Next from the last server wraps around to the first
    c.send('N')
    c.wait_for('Server : first.example')
    c.send('PS')
    fake_server.join()
    c.to_street()
    assert 'Testville' in c.lines[0]
    fake_server.end_game()
    c.finish()


@pytest.mark.parametrize('reply,error', [
    ('Not a metaserver', 'Bad metaserver reply "Not a metaserver"'),
    ('FATAL ERROR: database down',
     'Internal metaserver error "database down"'),
    ('MetaServer: Version 1.0\n', 'No servers listed on metaserver'),
])
def test_metaserver_error(fake_metaserver, curses_client, reply, error):
    meta = fake_metaserver(reply)
    c = curses_client(None, config=meta_config(meta))
    c.start()
    c.wait_for_prompt(SERVER_MENU)
    c.send('L')
    meta.answer(c)
    c.wait_for_prompt(SERVER_MENU)
    assert 'Cannot get metaserver details' in c.text
    assert error in c.text
    c.send('Q')
    assert c.wait_exit() == 1


def test_metaserver_unreachable(curses_client):
    # Nothing listens on port 1
    c = curses_client(None, config='MetaServer.URL = "http://127.0.0.1:1/"\n')
    c.start()
    c.wait_for_prompt(SERVER_MENU)
    c.send('L')
    c.wait_for_prompt(SERVER_MENU)
    assert 'Cannot get metaserver details' in c.text
    c.send('P')
    c.to_street()
    assert 'T>alk' not in c.cursor_line()
    c.quit()


def test_metaserver_from_start(fake_metaserver, fake_server, curses_client):
    """A server name of "(MetaServer)" goes straight to the list"""
    meta = fake_metaserver(FakeMetaServer.server_list([
        {'name': '127.0.0.1', 'port': fake_server.port}]))
    c = curses_client(None, config=meta_config(meta),
                      args=['-o', '(MetaServer)'])
    c.start()
    meta.answer(c)
    c.wait_for_prompt(SERVER_PROMPT)
    c.send('S')
    fake_server.join()
    c.to_street()
    fake_server.end_game()
    c.finish()


@pytest.mark.parametrize('server_name', ['(Prompt)', '(Single)'])
def test_special_server_names(fake_server, curses_client, server_name):
    """"(Prompt)" asks for the server straight away; "(Single)" plays
    single-player"""
    c = curses_client(None, args=['-o', server_name])
    c.start()
    if server_name == '(Prompt)':
        c.wait_for_prompt('Hostname: localhost')
        c.send('\x7f' * 9 + '127.0.0.1\r')
        c.wait_for_prompt('Port:', 'Port: 7902')
        c.send('\x7f' * 4 + '%d\r' % fake_server.port)
        fake_server.join()
        c.to_street()
        assert 'T>alk' in c.cursor_line()
        fake_server.end_game()
        c.finish()
    else:
        c.to_street()
        assert 'T>alk' not in c.cursor_line()
        c.quit()
