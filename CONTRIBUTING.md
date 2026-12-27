# Contributing to omarkable-kernel

Welcome! Pull requests and bug reports are welcome. This repository builds omarkable's Linux kernel from the source reMarkable publishes under GPL-2.0.

The [omarkable contributing guide](https://github.com/peconi/omarkable/blob/main/CONTRIBUTING.md) applies here too. Read its hard rules, bug reporting instructions, security guidance and code of conduct. The kernel license terms are below.

[AGENTS.md](AGENTS.md) lists every rule and command for this repository.

## Build on Linux

Build only on x86_64 or arm64 Linux. We have tested Ubuntu 24.04. Never build the kernel on a Mac.

1. Install the packages listed under "Building" in the [README](README.md).
2. Clone the repository with its submodule:

   ```sh
   git clone --recurse-submodules https://github.com/peconi/omarkable-kernel
   cd omarkable-kernel
   ```

3. Run `./build.sh`. It fetches the source, builds the kernel and fitImages, handles the stock modules and creates the package.

You can also run a single step. For example, `./build.sh kernel` builds the kernel. See "Building" in the README for the other steps.

## Run the checks

These checks run on any host, including a Mac.

1. Run `shellcheck -S warning build.sh fetch.sh tools/*.sh initramfs/*.sh`. Expect no output.
2. Run `bash -n build.sh fetch.sh tools/*.sh initramfs/*.sh && echo bash-n OK`. Look for `bash-n OK`.
3. Run `python3 -m py_compile tools/kcrc.py tools/modcrc.py tools/initramfs-check.py && echo py OK`. Look for `py OK`.

If you change the initramfs `/init` in `initramfs/omk-cryptinit.c`, both of these tests must pass on Linux before you try the change on a tablet.

1. Run `bash initramfs/test-init-host.sh`. Look for `RESULT pass=N fail=0`.
2. Run `bash initramfs/mutants.sh`. Every mutant must read `KILLED`, and the last line must show `survived=0 errors=0`.

## Test on a tablet

1. Test a kernel only in full mode, on the spare slot `root_b`. Follow [docs/testing.md](docs/testing.md) step by step. Never improvise.
2. Record the outcome in [docs/testing.md](docs/testing.md) under a dated Results heading. Leave out unit identifiers.

## Send a pull request

Fork the repository, create a branch and open a pull request from your fork against `main`. Explain the change and what you tested.

A config change that could disable the watchdog, `panic=` or the USB network is a safety change. Say so in both the commit and the pull request.

Never commit reMarkable's binaries, anything read from a tablet, fitImage, modules or tarballs. Git ignores `abi/`. Keep personal data and unit identifiers such as serial numbers and fuse words out of the repository.

## Report a bug

Open a [kernel issue](https://github.com/peconi/omarkable-kernel/issues). Include the fields from the product's bug report template and the kernel release. Include the output of `uname -r` and `omarkable-kernel status`.

Report security problems privately through the Security tab's "Report a vulnerability" option or by email to hello@omarkable.org.

## License

GPL-2.0-only applies to everything that becomes part of the kernel, including patches, config fragments and device-tree files. The MIT License applies to the scripts and `initramfs/omk-cryptinit.c`.

By contributing, you agree that your work is licensed under these terms. See [LICENSE](LICENSE).
