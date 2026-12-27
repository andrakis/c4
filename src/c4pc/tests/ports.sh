# ports.sh -- host ports for the tests that run servers and UDP cables here
# (test-tls.sh, test-tls-internet.sh), sourced by them. Tests run side by
# side, so no port is taken on trust: one is looked for that is free now, and
# after the program meant to have it has started, it is seen to have it, alone
# (has_port). Where it has not -- another test was quicker -- the caller stops
# it and goes round again with another port, PORT_TRIES times at most.
PORT_TRIES=10

# free_ports tcp|udp N: the first of N ports in a row free on 127.0.0.1.
# Below 32768, where Linux starts giving ports to outgoing connections.
free_ports () { python3 -I -c '
import random, socket, sys
kind = socket.SOCK_STREAM if sys.argv[1] == "tcp" else socket.SOCK_DGRAM
n = int(sys.argv[2])
for _ in range(1000):
    first, held = random.randrange(20000, 32768 - n), []
    try:
        for k in range(n):
            s = socket.socket(socket.AF_INET, kind); held.append(s)
            s.bind(("127.0.0.1", first + k))
        print(first); sys.exit(0)
    except OSError:
        pass
    finally:
        for s in held: s.close()
sys.exit("free_ports: no %d free %s ports in a row" % (n, sys.argv[1]))' $1 $2; }

# has_port tcp|udp PORT PID: wait for PID to have PORT (20 s at most); 1 where
# it ended instead, or another has the port too: QEMU's dgram netdev binds
# with SO_REUSEADDR, and two such get the same UDP port with no error, and one
# of them the other's packets.
has_port () {
  local f=-Haunp k have
  [ $1 = tcp ] && f=-Hltnp
  for k in $(seq 200); do
    have=$(ss $f "sport = :$2" 2> /dev/null)
    case $have in *"pid=$3,"*) [ $(printf '%s\n' "$have" | wc -l) = 1 ]; return ;; esac
    kill -0 $3 2> /dev/null || return 1
    sleep 0.1
  done
  return 1
}
