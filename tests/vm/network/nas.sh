# a NAS on a network of its own inside the VM: Movies for everybody, Private for ann (ann-pass, with a comma), announced by Avahi
[ -e /var/run ] || ln -s /run /var/run
ip netns add nas; ip link add v0 type veth peer name v1; ip link set v1 netns nas
ip addr add 10.9.0.1/24 dev v0; ip link set v0 up multicast on; ip route add 224.0.0.0/4 dev v0
ip -n nas addr add 10.9.0.2/24 dev v1; ip -n nas link set v1 up; ip -n nas link set lo up; ip -n nas route add 224.0.0.0/4 dev v1
mkdir -p /tmp/nas/{movies,private,state,etc/services,run}; echo film > /tmp/nas/movies/film.txt; echo secret > /tmp/nas/private/secret.txt; chmod -R 777 /tmp/nas/movies /tmp/nas/private
id ann > /dev/null 2>&1 || echo 'ann:x:1500:1500::/tmp:/usr/bin/nologin' >> /etc/passwd; grep -q ^nobody: /etc/passwd || echo 'nobody:x:65534:65534::/:/usr/bin/nologin' >> /etc/passwd
cat > /tmp/nas/smb.conf <<C
[global]
map to guest = Bad User
guest account = nobody
state directory = /tmp/nas/state
private dir = /tmp/nas/state
lock directory = /tmp/nas/state
cache directory = /tmp/nas/state
pid directory = /tmp/nas/state
ncalrpc dir = /tmp/nas/state/rpc
log file = /out/smbd.log
disable spoolss = yes
[Movies]
path = /tmp/nas/movies
guest ok = yes
read only = no
[Private]
path = /tmp/nas/private
valid users = ann
read only = no
C
printf 'an,pass\nan,pass\n' | smbpasswd -c /tmp/nas/smb.conf -L -s -a ann
printf '[server]\nhost-name=mynas\nuse-ipv6=no\nenable-dbus=no\n[publish]\npublish-hinfo=no\n' > /tmp/nas/etc/avahi-daemon.conf
echo '<?xml version="1.0"?><!DOCTYPE service-group SYSTEM "avahi-service.dtd"><service-group><name>My NAS; big</name><service><type>_smb._tcp</type><port>445</port></service></service-group>' > /tmp/nas/etc/services/smb.service
mkdir -p /etc/avahi /run/avahi-daemon
ip netns exec nas unshare -m sh -c 'mount --bind /tmp/nas/etc /etc/avahi; mount -t tmpfs tmpfs /run/avahi-daemon; exec avahi-daemon -f /etc/avahi/avahi-daemon.conf --no-drop-root --no-chroot' > /out/nas-avahi.log 2>&1 &
ip netns exec nas smbd -s /tmp/nas/smb.conf -F --no-process-group > /out/nas-smbd.log 2>&1 &
