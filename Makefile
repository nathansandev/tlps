# Root orchestration for the native TLPS implementations.

GO := go
GO_DIR := go
CMAKE := cmake
C_BUILD_DIR := c/build
CPP_BUILD_DIR := cpp/build

.DEFAULT_GOAL := test

.PHONY: all build build-all build-go build-c build-cpp build-rust
all: test

build: build-all

build-all: build-go build-c build-cpp build-rust

build-go:
	$(GO) -C $(GO_DIR) build ./...

build-c:
	$(CMAKE) -S c -B $(C_BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	$(CMAKE) --build $(C_BUILD_DIR)

build-cpp:
	$(CMAKE) -S cpp -B $(CPP_BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	$(CMAKE) --build $(CPP_BUILD_DIR)

build-rust:
	@if test -f rust/Cargo.toml; then cargo build --manifest-path rust/Cargo.toml; fi

.PHONY: test test-all test-go test-c test-cpp test-rust test-short test-coverage
test: test-all

test-all: test-go test-c test-cpp test-rust

test-go:
	$(GO) -C $(GO_DIR) test -race -count=1 ./...

test-c:
	$(CMAKE) -S c -B $(C_BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug
	$(CMAKE) --build $(C_BUILD_DIR)
	ctest --test-dir $(C_BUILD_DIR) --output-on-failure

test-cpp:
	$(CMAKE) -S cpp -B $(CPP_BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug
	$(CMAKE) --build $(CPP_BUILD_DIR)
	ctest --test-dir $(CPP_BUILD_DIR) --output-on-failure

test-rust:
	@if test -f rust/Cargo.toml; then cargo test --manifest-path rust/Cargo.toml; fi

test-short:
	$(GO) -C $(GO_DIR) test -short ./...

test-coverage:
	$(GO) -C $(GO_DIR) test -race -coverprofile=../coverage.out -covermode=atomic ./...
	$(GO) -C $(GO_DIR) tool cover -html=../coverage.out -o ../coverage.html

.PHONY: fmt vet staticcheck check clean help
fmt:
	$(GO) -C $(GO_DIR) fmt ./...

vet:
	$(GO) -C $(GO_DIR) vet ./...

staticcheck:
	cd $(GO_DIR) && go-staticcheck ./...

check: fmt vet test

clean:
	rm -rf coverage.out coverage.html $(C_BUILD_DIR) $(CPP_BUILD_DIR)
	$(GO) -C $(GO_DIR) clean ./...
	@if test -f rust/Cargo.toml; then cargo clean --manifest-path rust/Cargo.toml; fi

help:
	@printf '%s\n' \
		'tlps - Typed Language for Portable Schemas' \
		'' \
		'build          Build all available implementations' \
		'test           Test all available implementations' \
		'test-short     Run short Go tests' \
		'test-coverage  Run Go tests with coverage' \
		'fmt            Format the Go implementation' \
		'vet            Run Go vet' \
		'staticcheck    Run Go static analysis' \
		'check          Run formatting, vet, and tests' \
		'clean          Remove build artifacts'
