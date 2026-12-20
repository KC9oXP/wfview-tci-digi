! Stand-in for WSJT-X's shmem module (Qt QSharedMemory wrapper).
! wfview TCI Digi passes audio to the decoder directly, so no shared memory.
module shmem
contains
  logical function shmem_lock()
    shmem_lock=.true.
  end function shmem_lock
  logical function shmem_unlock()
    shmem_unlock=.true.
  end function shmem_unlock
end module shmem
