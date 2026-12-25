# Baked light against the path-traced reference, in hidden windows. cmake -DLAB=... -DCOMPARE=... -DOUT=... -P this
# Without the balls the two should agree but for noise; with them the bake misses the light the balls block.
file(MAKE_DIRECTORY "${OUT}")
function(shoot name technique frames)
	execute_process(COMMAND "${LAB}" --hidden --no-settings --resolution 640x360 --technique "${technique}" --frames ${frames}
		--save-view "${OUT}/${name}.png" --log "${OUT}/${name}.log" ${ARGN} RESULT_VARIABLE result)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "${name}: the lab exited with ${result}")
	endif()
endfunction()
function(compare a b limit)
	execute_process(COMMAND "${COMPARE}" "${OUT}/${a}.png" "${OUT}/${b}.png" --max-rmse ${limit} ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE said)
	message(STATUS "${a} against ${b} (limit ${limit}): ${said}")
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "${a} is too far from ${b}")
	endif()
endfunction()
shoot(reference_still "Path-traced reference" 600 --no-balls)
shoot(baked_still "Filament, baked light" 2 --no-balls)
compare(baked_still reference_still 0.025 --max-mean 0.002)
shoot(reference "Path-traced reference" 600)
shoot(baked "Filament, baked light" 2)
compare(baked reference 0.03) # With the balls' own shadows in the baked light; 0.035 without them.
# The grid that every pixel reads, in place of the lightmap, within the same limits.
shoot(grid_still "Filament, light grid" 2 --no-balls)
compare(grid_still reference_still 0.025 --max-mean 0.002)
shoot(grid "Filament, light grid" 2)
compare(grid reference 0.03)
# The room behind the partition, which only bounced light reaches: leaks through its 20 cm walls would show here.
set(back --look 2.6,1.7,-1.7,-1.5,1,-3.4)
shoot(reference_back "Path-traced reference" 600 ${back})
shoot(grid_back "Filament, light grid" 2 ${back})
compare(grid_back reference_back 0.02)
# Baked for a day, sixteen heights of the sun: at a height between two of them the light is close to a bake for that sun.
shoot(day_grid "Filament, light grid" 2 --sun-steps 16)
compare(day_grid reference 0.035)
shoot(day_baked "Filament, baked light" 2 --sun-steps 16)
compare(day_baked reference 0.035)
