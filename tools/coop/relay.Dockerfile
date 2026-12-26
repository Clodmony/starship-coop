# Starship Co-op relay server in a container: no port forwarding for players, and no Python on the server host.
#
#   docker build -f tools/coop/relay.Dockerfile -t starship-relay .
#   docker run -d --name starship-relay -p 46464:46464/udp --restart unless-stopped starship-relay
#
# Players then type the server's address as the relay server (default UDP port 46464). Extra arguments go to
# relay_server.py, for example --port 50000 (open that port in the firewall and in -p instead). The relay keeps no
# accounts and stores nothing; see relay_server.py for the optional admin port.
FROM python:3.12-alpine
WORKDIR /relay
COPY tools/coop/relay_server.py /relay/relay_server.py
EXPOSE 46464/udp
ENTRYPOINT ["python3", "-u", "/relay/relay_server.py"]
