CXX ?= g++
CXXFLAGS ?= -O3 -march=native -std=c++17 -Wall -Wextra -Wno-unused-parameter
all: bin/bpsim tools/champsim2bpt tools/libqemu_branch.so bin/gen_synthetic bin/mkhints bin/embsim
bin/embsim: src/embsim.cc src/predictors.h src/trace.h
	@mkdir -p bin; $(CXX) $(CXXFLAGS) -o $@ src/embsim.cc
bin/bpsim: src/sim.cc src/predictors.h src/trace.h
	@mkdir -p bin; $(CXX) $(CXXFLAGS) -o $@ src/sim.cc
bin/mkhints: tools/mkhints.cc src/predictors.h src/trace.h
	@mkdir -p bin; $(CXX) $(CXXFLAGS) -o $@ tools/mkhints.cc
bin/gen_synthetic: src/gen_synthetic.cc src/trace.h
	@mkdir -p bin; $(CXX) $(CXXFLAGS) -o $@ src/gen_synthetic.cc
tools/champsim2bpt: tools/champsim2bpt.cc src/trace.h
	$(CXX) -O2 -o $@ $<
tools/libqemu_branch.so: tools/qemu_branch_plugin.cc src/trace.h
	$(CXX) -O2 -shared -fPIC -o $@ $< $$(pkg-config --cflags glib-2.0) -lcapstone
clean:
	rm -rf bin tools/champsim2bpt tools/libqemu_branch.so
