# Makefile - build and test tlps

# =============================================================================
# Terminal colors (can be disabled by running: make NO_COLOR=1)
# =============================================================================
ifndef NO_COLOR
COLOR_RESET := \033[0m
COLOR_BOLD  := \033[1m

COLOR_BLUE  := \033[34m
COLOR_GREEN := \033[32m
COLOR_YELLOW:= \033[33m
COLOR_RED   := \033[31m
else
COLOR_RESET :=
COLOR_BOLD  :=
COLOR_BLUE  :=
COLOR_GREEN :=
COLOR_YELLOW:=
COLOR_RED   :=
endif

# =============================================================================
# Log prefixes
# =============================================================================
INFO  := $(COLOR_BLUE)[INFO]$(COLOR_RESET)
OK    := $(COLOR_GREEN)[OK]$(COLOR_RESET)
WARN  := $(COLOR_YELLOW)[WARN]$(COLOR_RESET)
ERR   := $(COLOR_RED)[ERROR]$(COLOR_RESET)
STEP  := $(COLOR_BOLD)==>$(COLOR_RESET)

# =============================================================================
# Logging helpers
# =============================================================================
define log_info
	@printf "$(STEP) $(INFO) %s\n" '$(1)'
endef

define log_ok
	@printf "$(OK) %s\n" '$(1)'
endef

define log_warn
	@printf "$(STEP) $(WARN) %s\n" '$(1)'
endef

define log_err
	@printf "$(ERR) %s\n" '$(1)'
endef

# =============================================================================
# Git-based version management
# =============================================================================
VERSION := $(shell sh -c '\
if tag=$$(git describe --tags --exact-match --match "v[0-9]*.[0-9]*.[0-9]*" 2>/dev/null); then \
  echo "$${tag}"; \
elif base=$$(git describe --tags --abbrev=0 --match "v[0-9]*.[0-9]*.[0-9]*" 2>/dev/null); then \
  count=$$(git rev-list --count "$$base"..HEAD 2>/dev/null || echo 0); \
  sha=$$(git rev-parse --short HEAD 2>/dev/null || echo unknown); \
  echo "$${base}-dev+$$count.$$sha"; \
elif git rev-parse --is-inside-work-tree >/dev/null 2>&1; then \
  count=$$(git rev-list --count HEAD 2>/dev/null || echo 0); \
  sha=$$(git rev-parse --short HEAD 2>/dev/null || echo unknown); \
  echo "v0.0.0-dev+$$count.$$sha"; \
else \
  echo "v0.0.0"; \
fi')

COMMIT := $(shell git rev-parse --short HEAD 2>/dev/null || echo "unknown")
BUILD_DATE := $(shell date -u +%Y-%m-%dT%H:%M:%SZ)

# =============================================================================
# Shell configuration
# =============================================================================
SHELL := /bin/bash

# =============================================================================
# Project-specific variables
# =============================================================================
STEP_PREFIX := ==>
PROJECT_NAME := tlps

# =============================================================================
# Go configuration
# =============================================================================
GO := go
GOFLAGS := -v
GOTEST := $(GO) test

# =============================================================================
# Default target
# =============================================================================
.DEFAULT_GOAL := all

# =============================================================================
# Build targets
# =============================================================================

.PHONY: all
all: test

.PHONY: test
test:
	$(call log_info,Running tlps tests)
	@$(GOTEST) -race -count=1 ./...
	$(call log_ok,tlps tests passed)

.PHONY: test-verbose
test-verbose:
	$(call log_info,Running tlps tests (verbose))
	@$(GOTEST) -race -v -count=1 ./...
	$(call log_ok,tlps tests passed)

.PHONY: test-coverage
test-coverage:
	$(call log_info,Running tlps tests with coverage)
	@$(GOTEST) -race -coverprofile=coverage.out -covermode=atomic ./...
	$(GO) tool cover -html=coverage.out -o coverage.html
	$(call log_ok,Coverage report generated: coverage.html)

.PHONY: test-short
test-short:
	$(call log_info,Running tlps tests (short mode))
	@$(GOTEST) -short ./...
	$(call log_ok,tlps tests passed)

.PHONY: lint
lint:
	@if ! command -v golangci-lint >/dev/null 2>&1; then \
		printf "\033[33m[WARN]\033[0m golangci-lint not installed\n\n"; \
		echo "  Install on Fedora:  sudo dnf install golangci-golangci-lint"; \
		echo "  Install on Ubuntu:  sudo apt install golangci-lint"; \
		echo "  Install on Arch:    sudo pacman -S golangci-lint"; \
		echo "  Or via Go install:  go install github.com/golangci/golangci-lint/cmd/golangci-lint@latest"; \
		echo ""; \
	elif golangci-lint run ./...; then \
		printf "\033[32m[OK]\033[0m Linting passed\n"; \
	else \
		exit 1; \
	fi

.PHONY: fmt
fmt:
	$(call log_info,Formatting code)
	@$(GO) fmt ./...
	$(call log_ok,Code formatted)

.PHONY: vet
vet:
	$(call log_info,Running go vet)
	@$(GO) vet ./...
	$(call log_ok,Vet passed)

.PHONY: clean
clean:
	$(call log_info,Cleaning build artifacts)
	@rm -f coverage.out coverage.html
	@$(GO) clean ./...
	$(call log_ok,Clean complete)

.PHONY: deps
deps:
	$(call log_info,Downloading dependencies)
	@$(GO) mod download
	@$(GO) mod tidy
	$(call log_ok,Dependencies resolved)

.PHONY: check
check: fmt vet lint test

.PHONY: help
help:
	@echo "tlps - TulipScript Schema Format"
	@echo ""
	@echo "Usage:"
	@echo "  make [target]"
	@echo ""
	@echo "Targets:"
	@echo "  all             - Run tests (default)"
	@echo "  test            - Run all tests"
	@echo "  test-verbose    - Run tests with verbose output"
	@echo "  test-coverage   - Run tests and generate coverage report"
	@echo "  test-short      - Run tests in short mode"
	@echo "  lint            - Run linters"
	@echo "  fmt             - Format code"
	@echo "  vet             - Run go vet"
	@echo "  clean           - Remove build artifacts"
	@echo "  deps            - Download and tidy dependencies"
	@echo "  check           - Run fmt, vet, lint, and test"
	@echo "  help            - Show this help message"

# =============================================================================
# Version info
# =============================================================================
.PHONY: version
version:
	@echo "Version:   $(VERSION)"
	@echo "Commit:    $(COMMIT)"
	@echo "BuildDate: $(BUILD_DATE)"
