# In the macOS shadow build's app directory, after make release:
# make -f Makefile.Release -f /path/to/tests/multiview/smoke.mk smoke
TEST_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
smoke:
	$(CXX) $(CXXFLAGS) $(INCPATH) -c $(TEST_DIR)smoke.cpp -o release/smoke.o
	$(LINK) $(LFLAGS) -o $(TARGET)-smoke $(filter-out release/main.o,$(OBJECTS)) release/smoke.o $(LIBS) -framework QtTest
