.PHONY: all ds ds-clean n900 n900-clean n900-dist n900-host n900-host-clean server server-clean

all: ds ds-clean pc pc-clean wii wii-clean

ds:
	$(MAKE) -C ./Makefiles -f makefile_ds

ds-clean:
	$(MAKE) -C ./Makefiles -f makefile_ds clean

pc:
	$(MAKE) -C ./Makefiles -f makefile_pc

pc-clean:
	$(MAKE) -C ./Makefiles -f makefile_pc clean

wii:
	$(MAKE) -C ./Makefiles -f makefile_rvl

wii-clean:
	$(MAKE) -C ./Makefiles -f makefile_rvl clean

n900:
	$(MAKE) -C ./Makefiles -f makefile_n900

n900-clean:
	$(MAKE) -C ./Makefiles -f makefile_n900 clean

n900-dist:
	$(MAKE) -C ./Makefiles -f makefile_n900 dist

n900-host:
	$(MAKE) -C ./Makefiles -f makefile_n900_host

n900-host-clean:
	$(MAKE) -C ./Makefiles -f makefile_n900_host clean

server:
	$(MAKE) -C ./Makefiles -f makefile_server

server-clean:
	$(MAKE) -C ./Makefiles -f makefile_server clean

editor-host:
	$(MAKE) -C ./Makefiles -f makefile_n900_host editor
