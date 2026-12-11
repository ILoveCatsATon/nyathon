# Linux test VM notes

How the throwaway Arch Linux VM for the Linux runs and the crash hunt is made. The VM lives in a
scratch folder and is deleted when the work is done. No passwords are used anywhere:
root is locked and login is by an ssh key made for the VM only.

## Host side (Windows, Git Bash)

1. Download the current Arch ISO from an official mirror and check it against the mirror's
   `sha256sums.txt`:
   `curl -sSL -o archlinux-x86_64.iso https://geo.mirror.pkgbuild.com/iso/latest/archlinux-x86_64.iso`
2. Create the VM (VirtualBox, 4 GB RAM, 1 CPU, NAT with ssh forwarded to 127.0.0.1:2227, a 20 GB
   dynamic disk). Use one CPU: on this PC Hyper-V owns AMD-V, so VirtualBox runs through Hyper-V's
   slower interface ("NEM" in `VBox.log`), and with 2 CPUs the guest kernel reported soft lockups
   of several minutes at a time.
   ```sh
   VBoxManage createvm --name nya6c --ostype ArchLinux_64 --basefolder "$D" --register
   VBoxManage modifyvm nya6c --memory 4096 --cpus 1 --nic1 nat --natpf1 "ssh,tcp,127.0.0.1,2227,,22" \
     --graphicscontroller vmsvga --vram 32 --audio-enabled off --boot1 disk --boot2 dvd
   VBoxManage createmedium disk --filename "$D/nya6c/nya6c.vdi" --size 20480 --variant Standard
   VBoxManage storagectl nya6c --name SATA --add sata --portcount 2
   VBoxManage storageattach nya6c --storagectl SATA --port 0 --type hdd --medium "$D/nya6c/nya6c.vdi"
   VBoxManage storageattach nya6c --storagectl SATA --port 1 --type dvddrive --medium "$D/archlinux-x86_64.iso"
   VBoxManage startvm nya6c --type headless
   ```
3. Make an ssh key (`ssh-keygen -t ed25519 -N "" -f nya6c_key`) and type it into the live ISO's
   root console with `VBoxManage controlvm nya6c keyboardputstring` (into
   `/root/.ssh/authorized_keys`, and a copy at `/root/nya6c_key.pub` for the provisioning script).
   Read the console with `VBoxManage controlvm nya6c screenshotpng FILE`.

## Provisioning (inside the live ISO, as root over ssh)

`provision.sh` partitions the VM's own empty disk `/dev/sda`, then runs:

```sh
pacstrap -K /mnt base linux openssh grub sudo base-devel gcc clang compiler-rt llvm make pkgconf \
  libx11 xorg-server-xvfb xorg-xauth xdotool nodejs zip unzip git
```

It then writes fstab, a DHCP network file, the locale, installs GRUB, enables `sshd`,
`systemd-networkd` and `systemd-resolved`, creates the user `nya` (wheel, passwordless sudo, the
ssh key) and the unprivileged user `fuzz` (no sudo, for the crash hunt), and locks root.
Then power off, detach the ISO (`--medium emptydrive`) and boot from the disk.

## Using it

- `vmrun.sh 'commands'` copies the tracked files of the repo (working tree, uncommitted edits
  included) into a fresh `~/w/nyathon` in the VM and runs the commands there.
- Start long runs detached inside the VM (`setsid nohup sh script > log 2>&1 < /dev/null &`)
  with a marker file at the end, so a dropped ssh connection or a Windows sign-out does not
  cut them short. If Windows ends the session, VirtualBox saves the VM; power it off and boot
  it fresh rather than resuming.
- The test runs: `xvfb-run -a -s "-noreset" make test`, the same with `CC=clang` after
  `make clean`, and `xvfb-run -a -s "-noreset" make SAN=1 test`.
- The crash hunt runs as `fuzz` in its own folder (see `tools/fuzz/README.md`).

## Removing it

`VBoxManage controlvm nya6c poweroff`, then `VBoxManage unregistervm nya6c --delete`, then delete
the ISO.
