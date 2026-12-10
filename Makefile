LABS := lab_1 lab_2 lab_3 lab_4 lab_5 lab_6_8

.PHONY: all clean $(LABS)

all: $(LABS)

$(LABS):
	$(MAKE) -C $@/src

clean:
	@for lab in $(LABS); do $(MAKE) -C $$lab/src clean || exit; done
