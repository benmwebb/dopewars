"""The curses client against a fake server (see fakeserver.py): checks
that it shows what the server sends, sends the right messages back, and
survives messages that a real server would never send. Unix only (see
terminal.py)."""

import re

import pytest

from cursesclient import PRESS_ANY_KEY
from dopeproto import *
from fakeserver import HOSTILE_MESSAGES, PlayerState


@pytest.fixture
def client(fake_server, curses_client):
    """A curses client that has joined the fake server's game, with
    Fakeium and Mockaine (but not Stubweed) for sale"""
    c = curses_client(fake_server.port)
    c.start()
    c.connect()
    # The client is now connecting; the fake server accepts it
    fake_server.join(prices=[123, 4567, 0])
    c.to_street()
    return c


def end_game(fake_server, client):
    fake_server.end_game()
    client.finish()


def test_shows_server_data(fake_server, client):
    assert fake_server.client_name == 'Alice'
    assert 'Testville' in client.lines[0]
    assert 'Hey dude, the prices of things here are:' in client.text
    assert 'A. Fakeium' in client.text and '$123' in client.text
    assert 'B. Mockaine' in client.text and '$4,567' in client.text
    assert 'Stubweed' not in client.text
    # The name for bitches comes from the server too
    assert 'Minions' in client.lines[0] or 'minions' in client.lines[0]
    end_game(fake_server, client)


def test_buy(fake_server, client):
    client.send('B')
    client.wait_for_prompt('What do you wish to buy?')
    client.send('B')
    client.wait_for_prompt('How many do you buy?')
    client.send('2\r')
    assert fake_server.wait_for(C_BUYOBJECT).data == 'drug^1^2'
    end_game(fake_server, client)


def test_jet(fake_server, client):
    client.send('J')
    client.wait_for_prompt('Where to, dude ?')
    assert '4. Fakeham' in client.text
    client.send('3')
    assert fake_server.wait_for(C_REQUESTJET).data == '2'
    end_game(fake_server, client)


def test_question(fake_server, client):
    fake_server.send(C_QUESTION, 'YN^Do you like tests?')
    client.wait_for_prompt('[Yes/No]')
    assert 'Do you like tests?' in client.cursor_line()
    client.send('Y')
    assert fake_server.wait_for(C_ANSWER).data == 'Y'
    end_game(fake_server, client)


def test_messages(fake_server, client):
    fake_server.send(C_JOIN, 'Bob^2')
    client.wait_for('Bob joins the game!')
    fake_server.send(C_MSG, 'hi Alice', sender=2)
    client.wait_for('Bob: hi Alice')
    fake_server.send(C_LEAVE, 'Bob', sender=2)
    client.wait_for('Bob has left the game.')
    fake_server.print_message('A message from the server')
    client.wait_for('A message from the server')
    end_game(fake_server, client)


@pytest.mark.parametrize('code,text', [
    (C_QUIT, 'The server has terminated'),
    (C_PUSH, 'You have been pushed from the server'),
])
def test_server_ends_connection(fake_server, client, code, text):
    """The game carries on in single-player mode"""
    fake_server.send(code)
    client.wait_for(text)
    client.to_street()
    assert 'T>alk' not in client.cursor_line()
    client.quit()


def test_connection_lost(fake_server, client):
    fake_server.close()
    client.wait_for('Connection to server lost!')
    client.to_street()
    assert 'T>alk' not in client.cursor_line()
    client.quit()


def test_trade_ignored(fake_server, client):
    """Trading was never implemented, so the client ignores C_TRADE,
    and carries on as before"""
    fake_server.send(C_TRADE)
    fake_server.print_message('Still here')
    client.wait_for('Still here')
    press_any_key(client)
    client.to_street()
    client.send('J')
    client.wait_for_prompt('Where to, dude ?')
    client.send('2')
    assert fake_server.wait_for(C_REQUESTJET).data == '1'
    end_game(fake_server, client)


def test_oversized_line(fake_server, client):
    """A line longer than the client's read buffer drops the connection"""
    fake_server.send_oversized_line()
    client.wait_for('Connection to server lost!')
    client.to_street()
    client.quit()


@pytest.mark.parametrize('line', [m[1] for m in HOSTILE_MESSAGES],
                         ids=[m[0] for m in HOSTILE_MESSAGES])
def test_hostile_message(fake_server, client, line):
    """The client survives the message, and still responds"""
    fake_server.send_raw(line)
    fake_server.print_message('Still here')
    client.dismiss_until('Still here')
    end_game(fake_server, client)


# Player flags (PlayerFlags in dopewars.h)
SPYINGON, FIGHTING = 1 << 4, 1 << 5


def set_player(fake_server, client, **fields):
    """Change the client's player data (see PlayerState) and send it"""
    for name, value in fields.items():
        setattr(fake_server.player, name, value)
    fake_server.send_update()
    client.settle()


def press_any_key(client):
    client.wait_for_prompt(PRESS_ANY_KEY)
    client.send(' ')


def test_drop(fake_server, client):
    """Drugs with no price here (Stubweed) can only be dropped"""
    assert 'D>rop' not in client.cursor_line()
    set_player(fake_server, client, drugs=[0, 0, 5])
    client.to_street()
    assert 'D>rop' in client.cursor_line()
    client.send('D')
    client.wait_for_prompt('What do you want to drop?')
    assert "You can't get any cash for the following carried things" \
        in client.text
    assert 'A. Stubweed' in client.text
    client.send('A')
    client.wait_for_prompt('How many do you drop?')
    client.send('3\r')
    assert fake_server.wait_for(C_BUYOBJECT).data == 'drug^2^-3'
    end_game(fake_server, client)


def received_after(fake_server, code):
    """Wait for a message with the given code; return the codes and data
    of every message received before it (since the last call)"""
    start = len(fake_server.received)
    fake_server.wait_for(code)
    return [(m.code, m.data) for m in fake_server.received[start:-1]]


def gun_shop_do(client, *keys):
    """At the gun shop's prompt, press `keys`"""
    client.wait_for_prompt('L>eave?')
    client.send(keys[0])
    for key in keys[1:]:
        client.wait_for_prompt('What do you wish to buy?',
                               'What do you wish to sell?')
        client.send(key)


def test_gun_shop(fake_server, client):
    # With no minions, only two guns can be carried
    set_player(fake_server, client, cash=1000, bitches=0)
    fake_server.send(C_GUNSHOP)
    client.wait_for_prompt('L>eave?')
    assert 'A. Pea Shooter' in client.text and '$500' in client.text
    assert 'B. Water Pistol' in client.text and '$300' in client.text

    gun_shop_do(client, 'S')
    client.wait_for("You don't have any guns to sell!")
    press_any_key(client)

    gun_shop_do(client, 'B', 'A')
    # The client updates its own stats, before the server confirms
    client.wait_for_prompt('L>eave?')
    assert re.search(r'Pea Shooter\s+1', client.text), client.text
    assert '$500' in client.lines[3]

    gun_shop_do(client, 'S', 'B')
    client.wait_for("You don't have any to sell!")
    press_any_key(client)

    gun_shop_do(client, 'B', 'B')
    gun_shop_do(client, 'B')
    client.wait_for("You'll need more minions to carry any more guns!")
    press_any_key(client)

    gun_shop_do(client, 'S', 'A')
    client.wait_for_prompt('L>eave?')
    assert not re.search(r'Pea Shooter\s+1', client.text), client.text
    # Keys that aren't guns do nothing
    gun_shop_do(client, 'B', 'Z')
    gun_shop_do(client, 'L')
    # What the client did is sent once it leaves the shop
    assert received_after(fake_server, C_DONE) == [
        (C_BUYOBJECT, 'gun^0^1'), (C_BUYOBJECT, 'gun^1^1'),
        (C_BUYOBJECT, 'gun^0^-1')]
    end_game(fake_server, client)


@pytest.mark.parametrize('fields,error', [
    ({'cash': 100}, "You don't have enough cash to buy that gun!"),
    ({'coat_size': 2}, "You don't have enough space to carry that gun!"),
])
def test_gun_shop_cannot_buy(fake_server, client, fields, error):
    set_player(fake_server, client, **fields)
    fake_server.send(C_GUNSHOP)
    client.wait_for_prompt('L>eave?')
    client.send('B')
    client.wait_for_prompt('What do you wish to buy?')
    client.send('A')
    client.wait_for(error)
    press_any_key(client)
    client.wait_for_prompt('L>eave?')
    client.send('L')
    fake_server.wait_for(C_DONE)
    assert not [m for m in fake_server.received if m.code == C_BUYOBJECT]
    end_game(fake_server, client)


def test_loan_shark_too_much(fake_server, client):
    set_player(fake_server, client, cash=100)
    fake_server.send(C_LOANSHARK)
    client.wait_for_prompt('How much money do you pay back?')
    client.send('1000\r')
    client.wait_for("You don't have that much money!")
    press_any_key(client)
    client.wait_for_prompt('How much money do you pay back?')
    # Rubbing out some of what was typed
    client.send('99\x7f\x7f50\r')
    assert received_after(fake_server, C_DONE) == [(C_PAYLOAN, '50')]
    end_game(fake_server, client)


def test_bank(fake_server, client):
    set_player(fake_server, client, cash=2000, bank=10)
    fake_server.send(C_BANK)
    client.wait_for_prompt('L>eave ?')
    client.send('D')
    client.wait_for_prompt('How much money?')
    client.send('5000\r')
    client.wait_for("You don't have that much money!")
    press_any_key(client)

    client.wait_for_prompt('L>eave ?')
    client.send('W')
    client.wait_for_prompt('How much money?')
    client.send('20\r')
    client.wait_for("There isn't that much money in the bank...")
    press_any_key(client)

    # Amounts can have a decimal point and a suffix
    client.wait_for_prompt('L>eave ?')
    client.send('D')
    client.wait_for_prompt('How much money?')
    client.send('1.5k\r')
    # Just the one transaction
    assert received_after(fake_server, C_DONE) == [(C_DEPOSIT, '1500')]

    fake_server.send(C_BANK)
    client.wait_for_prompt('L>eave ?')
    client.send('L')
    assert received_after(fake_server, C_DONE) == []
    end_game(fake_server, client)


@pytest.mark.parametrize('key,prompt,code', [
    ('S', 'Whom do you want to spy on?', C_SPYON),
    ('T', 'Whom do you want to tip the cops off to?', C_TIPOFF),
])
def test_errand_on_player(fake_server, client, key, prompt, code):
    fake_server.send(C_JOIN, 'Bob^2')
    client.wait_for('Bob joins the game!')
    client.to_street()
    assert 'G>ive' in client.cursor_line()
    client.send('G')
    client.wait_for_prompt('N>o errand ?')
    assert 'Choose an errand to give one of your minions...' in client.text
    assert '(cost: $20,000)' in client.text
    assert '(cost: $10,000)' in client.text
    client.send(key)
    client.wait_for_prompt(prompt)
    assert 'A. Bob' in client.text
    client.send('A')
    msg = fake_server.wait_for(code)
    assert msg.sender == '2'
    end_game(fake_server, client)


def test_errand_no_other_players(fake_server, client):
    client.send('G')
    client.wait_for_prompt('N>o errand ?')
    client.send('S')
    client.wait_for('No other players are currently logged on!')
    press_any_key(client)
    client.to_street()
    assert not [m for m in fake_server.received if m.code == C_SPYON]
    end_game(fake_server, client)


@pytest.mark.parametrize('answer', ['Y', 'N'])
def test_sack_bitch(fake_server, client, answer):
    client.send('G')
    client.wait_for_prompt('N>o errand ?')
    client.send('G')
    client.wait_for_prompt('Are you sure? [Y/N]')
    client.send(answer)
    client.to_street()
    # Something the client always sends, to be sure it has had its say
    client.send('J')
    client.wait_for_prompt('Where to, dude ?')
    client.send('2')
    fake_server.wait_for(C_REQUESTJET)
    sacked = [m for m in fake_server.received if m.code == C_SACKBITCH]
    assert len(sacked) == (1 if answer == 'Y' else 0)
    end_game(fake_server, client)


@pytest.mark.parametrize('bitches', [8, 0])
def test_contact_spies(fake_server, client, bitches):
    """A player with spies can contact them, even with no minions left"""
    set_player(fake_server, client, flags=SPYINGON, bitches=bitches)
    client.to_street()
    assert 'G>ive' in client.cursor_line()
    client.send('G')
    client.wait_for_prompt('N>o errand ?')
    assert 'C>ontact your spies' in client.text
    assert ('S>py on another dealer' in client.text) == (bitches > 0)
    client.send('C')
    fake_server.wait_for(C_CONTACTSPY)
    end_game(fake_server, client)


def test_spy_report(fake_server, client):
    fake_server.send(C_JOIN, 'Bob^2')
    client.wait_for('Bob joins the game!')
    bob = PlayerState(fake_server.game)
    bob.drugs = [7, 0, 0]
    bob.drug_values = [700, 0, 0]
    bob.guns = [0, 2]
    fake_server.send(C_UPDATE, bob.encode(), sender=2)
    client.wait_for('Spy reports for Bob')
    client.wait_for_prompt(PRESS_ANY_KEY)
    assert 'Things...' in client.text
    assert re.search(r'Fakeium\s+7', client.text), client.text
    client.send(' ')
    client.wait_for('Guns...')
    client.wait_for_prompt(PRESS_ANY_KEY)
    assert re.search(r'Water Pistol\s+2', client.text), client.text
    client.send(' ')
    # Then back to our own stats
    client.to_street()
    assert 'Fakeium' not in client.lines[3]
    end_game(fake_server, client)


def fight(fake_server, text, flags, attacker='Officer Fake', defender='',
          ai=None):
    """Send a fight message (see ReceiveFightMessage() in message.c).
    `flags` is the fight point, then 0/1 for "can run", "loot" and "can
    fire"."""
    fake_server.send(C_FIGHTPRINT, '%s^%s^100^0^deputy^0^0^%s^%s'
                     % (attacker, defender, flags, text), ai=ai)


def test_fight_stand_and_run(fake_server, client):
    fight(fake_server, 'Officer Fake is chasing you!', F_ARRIVED + '101')
    client.wait_for_prompt('Q>uit?')
    assert 'Officer Fake is chasing you!' in client.text
    line = client.cursor_line()
    # No guns, so S>tand rather than F>ight; can't deal while they're here
    assert 'S>tand' in line and 'F>ight' not in line
    assert 'R>un' in line and 'D>eal' not in line
    client.send('S')
    assert fake_server.wait_for(C_FIGHTACT).data == 'S'

    fight(fake_server, 'You failed to get away!', F_FAILFLEE + '100')
    client.wait_for('You failed to get away!')
    client.wait_for_prompt('Q>uit?')
    assert 'S>tand' not in client.cursor_line()
    client.send('R')
    assert fake_server.wait_for(C_FIGHTACT).data == 'R'

    fight(fake_server, 'Officer Fake has given up', F_LASTLEAVE + '000')
    client.wait_for('Officer Fake has given up')
    client.wait_for_prompt('Q>uit?')
    line = client.cursor_line()
    assert 'D>eal things' in line and 'R>un' not in line
    client.send('D')
    fake_server.wait_for(C_DONE)
    client.to_street()
    end_game(fake_server, client)


def test_fight_with_gun(fake_server, client):
    set_player(fake_server, client, guns=[1, 0], flags=FIGHTING)
    fight(fake_server, 'Officer Fake is chasing you!', F_ARRIVED + '001')
    client.wait_for_prompt('Q>uit?')
    line = client.cursor_line()
    assert 'F>ight' in line and 'S>tand' not in line
    assert 'D>eal things' in line
    client.send('F')
    assert fake_server.wait_for(C_FIGHTACT).data == 'F'

    # Dealing during a fight goes back to the street, which offers to
    # go back to the fight
    client.wait_for_prompt('Q>uit?')
    client.send('D')
    client.to_street()
    assert 'F>ight' in client.cursor_line()
    assert 'J>et' not in client.cursor_line()
    client.send('F')
    client.wait_for_prompt('Q>uit?')
    assert 'Do you' in client.cursor_line()

    # Running when there is nowhere to run to here means jetting
    client.send('R')
    client.wait_for_prompt('Where to, dude ?')
    client.send('2')
    assert fake_server.wait_for(C_REQUESTJET).data == '1'

    # Quitting during a fight needs confirmation
    fight(fake_server, 'Officer Fake follows you!', F_ARRIVED + '101')
    client.wait_for('Officer Fake follows you!')
    client.wait_for_prompt('Q>uit?')
    client.send('Q')
    client.wait_for_prompt('Are you sure you want to quit? [Y/N]')
    client.send('N')
    client.wait_for_prompt('Q>uit?')
    assert not [m for m in fake_server.received if m.code == C_WANTQUIT]
    client.send('Q')
    client.wait_for_prompt('Are you sure you want to quit? [Y/N]')
    client.send('Y')
    fake_server.wait_for(C_WANTQUIT)
    end_game(fake_server, client)


def test_subway_flash(fake_server, client):
    fake_server.send(C_SUBWAYFLASH)
    client.wait_for('S U B W A Y')
    # Then the location again
    fake_server.send_prices()
    client.to_street()
    assert 'Testville' in client.lines[0]
    end_game(fake_server, client)


def test_rename(fake_server, client):
    fake_server.send(C_JOIN, 'Bob^2')
    client.wait_for('Bob joins the game!')
    fake_server.send(C_RENAME, 'Robert', sender=2)
    client.wait_for('Bob will now be known as Robert.')
    press_any_key(client)
    client.to_street()
    client.send('P')
    client.wait_for_prompt('(talk privately to) ?')
    assert 'A. Robert' in client.text
    client.send('A')
    client.wait_for_prompt('Talk:')
    client.send('hi\r')
    msg = fake_server.wait_for(C_MSGTO)
    assert (msg.sender, msg.data) == ('2', 'hi')
    client.wait_for('Alice->Robert: hi')
    end_game(fake_server, client)


def test_high_scores_during_game(fake_server, client):
    client.send('L')
    client.wait_for_prompt('P>layers or S>cores?')
    client.send('S')
    fake_server.wait_for(C_REQUESTSCORE)
    fake_server.send(C_STARTHISCORE)
    fake_server.send(C_HISCORE, '0^B$1,000,000  01-01-1985  Bob')
    fake_server.send(C_HISCORE, '1^N$-500  01-01-1985  Carol')
    # Out-of-range entries are ignored
    fake_server.send(C_HISCORE, '99^NEve')
    # Anything but "end" goes back to the game
    fake_server.send(C_ENDHISCORE)
    client.wait_for_prompt(PRESS_ANY_KEY)
    assert 'H I G H   S C O R E S' in client.text
    assert client.lines[2].startswith('$1,000,000  01-01-1985  Bob')
    assert client.lines[3].startswith('$-500  01-01-1985  Carol')
    assert 'Eve' not in client.text
    client.send(' ')
    fake_server.send_prices()
    client.to_street()
    assert 'H I G H' not in client.text
    end_game(fake_server, client)


def message_area(client):
    """The lines of the message area (between the stats and the
    separator), without the frame (drawn with "x", as pyte doesn't
    translate the line-drawing characters)"""
    return [re.sub(r'^ ?x|x *$', '', line) for line in client.lines[10:14]]


def test_scroll_messages(fake_server, client):
    for i in range(12):
        fake_server.send(C_MSG, 'message %02d' % i, sender='')
    client.wait_for('message 11')
    client.to_street()
    # A message too long for one line wraps
    fake_server.print_message('flush')
    client.dismiss_until('flush')
    fake_server.send(C_MSG, 'L' * 100)
    client.wait_for('L' * 50)
    client.to_street()
    area = message_area(client)
    assert 'message 10' in area[0] and 'message 11' in area[1]
    assert area[2].endswith('L' * 20) and area[3].startswith('L')

    # "-" scrolls up a page, past the long message's first line
    client.send('-')
    client.settle()
    area = message_area(client)
    assert 'message 06' in area[0] and 'message 09' in area[3]
    # Scrolling up too far stops at the first message
    client.send('----')
    client.settle()
    assert 'message 00' in message_area(client)[0]
    # And down again
    client.send('+')
    client.settle()
    assert 'message 04' in message_area(client)[0]
    client.send('++++')
    client.settle()
    assert message_area(client)[3].startswith('L')
    end_game(fake_server, client)


def test_resize(fake_server, client):
    """The client redraws to fit the terminal's new size"""
    client.resize(40, 100)
    client.wait_for_prompt('Q>uit?')
    assert client.screen.cursor.y == 38
    assert 'Testville' in client.lines[0]
    assert len(client.lines[0]) > 80
    client.resize(24, 80)
    client.wait_for_prompt('Q>uit?')
    assert client.screen.cursor.y == 22
    assert 'Testville' in client.lines[0]
    assert 'A. Fakeium' in client.text
    end_game(fake_server, client)
