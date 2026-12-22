root := ../../..
multi := $(root)/build-wasm/wasm
single := $(root)/build-wasm-single/wasm
image := local-mgba/wasm:2.0
docker_run := docker run --rm -v "$(abspath $(root)):/home/mgba/src"

.PHONY: build image stage
image:
	docker build -t $(image) docker
	@echo 'Image Built Successfully!'

build:
	@printf '\n[1/2] Building threaded WASM (build-wasm/)\n'
	$(docker_run) -e CMAKE_FLAGS=-DWASM_THREADS=ON $(image)
	@printf '\n[2/2] Building single-threaded WASM (build-wasm-single/)\n'
	$(docker_run) -e BUILD_DIR=build-wasm-single -e CMAKE_FLAGS=-DWASM_THREADS=OFF $(image)
	@echo 'mGBA-wasm built successfully!'

stage:
	mkdir -p dist/single
	cp $(addprefix $(multi)/,mgba.wrapper.js mgba.js mgba.wasm mgba.wasm.map mgba.data mgba.d.ts) dist/
	cp $(addprefix $(single)/,mgba.js mgba.wasm mgba.wasm.map) dist/single/
	sed "s|'\./mgba.data'|'../mgba.data'|" $(single)/mgba.wrapper.js > dist/single/mgba.wrapper.js
