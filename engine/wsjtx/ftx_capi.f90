! wfview TCI Digi - C interface to the WSJT-X FT8/FT4 decoders and encoders.
! The decoders and encoders are WSJT-X code (Joe Taylor K1JT, Steve Franke K9AN,
! Bill Somerville G4WJS and the WSJT Development Team), GPLv3.
! This file only adds a plain C calling interface.  GPLv3.
module ftx_capi
  use iso_c_binding
  use ft8_decode, only: ft8_decoder
  use ft4_decode, only: ft4_decoder
  implicit none

  ! C callback: void cb(void *user, int snr, float dt, float freq,
  !                     const char *msg37, int nap, float qual)
  abstract interface
     subroutine c_decode_cb(user,snr,dt,freq,msg,nap,qual) bind(C)
       import :: c_ptr, c_int, c_float, c_char
       type(c_ptr), value :: user
       integer(c_int), value :: snr
       real(c_float), value :: dt, freq
       character(kind=c_char), dimension(*) :: msg
       integer(c_int), value :: nap
       real(c_float), value :: qual
     end subroutine c_decode_cb
  end interface

  type, extends(ft8_decoder) :: capi_ft8
     type(c_funptr) :: cb = c_null_funptr
     type(c_ptr) :: user = c_null_ptr
  end type capi_ft8
  type, extends(ft4_decoder) :: capi_ft4
     type(c_funptr) :: cb = c_null_funptr
     type(c_ptr) :: user = c_null_ptr
  end type capi_ft4

  type(capi_ft8), save :: g8
  ! Live: WSJT-X's wall-clock bail-outs (pass 41 stops at 13.4 s, the subtraction at 14.3 s), as
  ! WSJT-X itself runs. Off: no bail-outs, as jt9 -d decodes a file.
  logical, save :: live_mode = .false.
  type(capi_ft4), save :: g4

contains

  subroutine ftx_set_live(n) bind(C,name="ftx_set_live")
    integer(c_int), value :: n
    live_mode = (n.ne.0)
  end subroutine ftx_set_live

  subroutine fwd(cb,user,snr,dt,freq,decoded,nap,qual)
    type(c_funptr), intent(in) :: cb
    type(c_ptr), intent(in) :: user
    integer, intent(in) :: snr, nap
    real, intent(in) :: dt, freq, qual
    character(len=37), intent(in) :: decoded
    procedure(c_decode_cb), pointer :: f
    character(kind=c_char) :: buf(38)
    integer :: i
    if(.not.c_associated(cb)) return
    call c_f_procpointer(cb,f)
    do i=1,37
       buf(i)=decoded(i:i)
    enddo
    buf(38)=c_null_char
    call f(user,int(snr,c_int),real(dt,c_float),real(freq,c_float),buf, &
         int(nap,c_int),real(qual,c_float))
  end subroutine fwd

  subroutine cb8(this,sync,snr,dt,freq,decoded,nap,qual)
    class(ft8_decoder), intent(inout) :: this
    real, intent(in) :: sync
    integer, intent(in) :: snr
    real, intent(in) :: dt
    real, intent(in) :: freq
    character(len=37), intent(in) :: decoded
    integer, intent(in) :: nap
    real, intent(in) :: qual
    select type(this)
    type is (capi_ft8)
       call fwd(this%cb,this%user,snr,dt,freq,decoded,nap,qual)
    end select
  end subroutine cb8

  subroutine cb4(this,sync,snr,dt,freq,decoded,nap,qual)
    class(ft4_decoder), intent(inout) :: this
    real, intent(in) :: sync
    integer, intent(in) :: snr
    real, intent(in) :: dt
    real, intent(in) :: freq
    character(len=37), intent(in) :: decoded
    integer, intent(in) :: nap
    real, intent(in) :: qual
    select type(this)
    type is (capi_ft4)
       call fwd(this%cb,this%user,snr,dt,freq,decoded,nap,qual)
    end select
  end subroutine cb4

  subroutine c2f(c,f)
    character(kind=c_char), dimension(*), intent(in) :: c
    character(len=*), intent(out) :: f
    integer :: i
    f=' '
    do i=1,len(f)
       if(c(i).eq.c_null_char) exit
       f(i:i)=c(i)
    enddo
  end subroutine c2f

  ! FT8: iwave = 15 s at 12000 Hz (180000 int16), starting at the slot start.
  ! nzhsym = 41, 47 or 50 (WSJT-X's early / middle / final passes) - or 50 alone.
  ! nutc = hhmmss of the slot.  ndepth 1..3.  nqsoprogress 0..5 (WSJT-X).
  subroutine ftx_ft8_decode(iwave,nutc,nzhsym,nfa,nfb,nfqso,nftx,ndepth,   &
       nqsoprogress,lapon,lapcqonly,ncontest,mycall,hiscall,hisgrid,      &
       cb,user) bind(C,name="ftx_ft8_decode")
    integer(c_short), intent(in) :: iwave(180000)
    integer(c_int), value :: nutc,nzhsym,nfa,nfb,nfqso,nftx,ndepth
    integer(c_int), value :: nqsoprogress,lapon,lapcqonly,ncontest
    character(kind=c_char), dimension(*), intent(in) :: mycall,hiscall,hisgrid
    type(c_funptr), value :: cb
    type(c_ptr), value :: user
    character(len=12) :: my12,his12
    character(len=6) :: grid6
    logical :: newdat,ap,apcq,again,ltry_a8
    logical(1) :: ldisk
    integer(2) :: w(180000)
    call c2f(mycall,my12)
    call c2f(hiscall,his12)
    call c2f(hisgrid,grid6)
    g8%cb=cb
    g8%user=user
    w=iwave
    if(nzhsym.ge.1 .and. nzhsym.le.50) w(nzhsym*3456+1:)=0   ! as jt9 does
    newdat=.true.
    ap=(lapon.ne.0)
    apcq=(lapcqonly.ne.0)
    again=.false.
    ltry_a8=.false.
    ldisk=.not.live_mode  ! live: WSJT-X's own time limits for the early passes
    call g8%decode(cb8,w,int(nqsoprogress),int(nfqso),int(nftx),newdat,   &
         int(nutc),int(nfa),int(nfb),int(nzhsym),int(ndepth),0.0,         &
         int(ncontest),again,ap,ltry_a8,apcq,0,my12,his12,grid6,ldisk)
  end subroutine ftx_ft8_decode

  ! FT4: iwave = 72576 int16 at 12000 Hz (6.048 s) starting at the slot start.
  subroutine ftx_ft4_decode(iwave,nfa,nfb,nfqso,ndepth,nqsoprogress,      &
       lapcqonly,ncontest,mycall,hiscall,cb,user) bind(C,name="ftx_ft4_decode")
    integer(c_short), intent(in) :: iwave(72576)
    integer(c_int), value :: nfa,nfb,nfqso,ndepth,nqsoprogress,lapcqonly,ncontest
    character(kind=c_char), dimension(*), intent(in) :: mycall,hiscall
    type(c_funptr), value :: cb
    type(c_ptr), value :: user
    character(len=12) :: my12,his12
    integer(2) :: w(72576)
    call c2f(mycall,my12)
    call c2f(hiscall,his12)
    g4%cb=cb
    g4%user=user
    w=iwave
    call g4%decode(cb4,w,int(nqsoprogress),int(nfqso),int(nfa),int(nfb),  &
         int(ndepth),lapcqonly.ne.0,int(ncontest),my12,his12)
  end subroutine ftx_ft4_decode

  ! Encode a message.  mode 8 = FT8 (79 tones), 4 = FT4 (103 tones).
  ! msgsent gets the message as it will be decoded (38 chars incl. NUL).
  ! Returns the number of tones, or 0 if the message cannot be encoded.
  integer(c_int) function ftx_encode(mode,msg,msgsent,itone) bind(C,name="ftx_encode")
    use packjt77
    integer(c_int), value :: mode
    character(kind=c_char), dimension(*), intent(in) :: msg
    character(kind=c_char), dimension(38), intent(out) :: msgsent
    integer(c_int), intent(out) :: itone(*)
    character(len=37) :: m37,sent37
    integer :: i3,n3,i,it8(79),it4(103)
    integer(1) :: bits(77)
    call c2f(msg,m37)
    sent37=' '
    ftx_encode=0
    if(mode.eq.8) then
       i3=-1
       n3=-1
       call genft8(m37,i3,n3,sent37,bits,it8)
       do i=1,79
          itone(i)=it8(i)
       enddo
       ftx_encode=79
    else if(mode.eq.4) then
       call genft4(m37,0,sent37,bits,it4)
       do i=1,103
          itone(i)=it4(i)
       enddo
       ftx_encode=103
    endif
    do i=1,37
       msgsent(i)=sent37(i:i)
    enddo
    msgsent(38)=c_null_char
    if(len_trim(sent37).eq.0) ftx_encode=0
  end function ftx_encode

  ! Make the audio for a set of tones at sample rate fs and base tone f0.
  ! Returns the number of samples written to wave (needs nsym*nsps(fs)+extra).
  integer(c_int) function ftx_wave(mode,itone,fs,f0,wave,maxn) bind(C,name="ftx_wave")
    integer(c_int), value :: mode, maxn
    integer(c_int), intent(in) :: itone(*)
    real(c_float), value :: fs, f0
    real(c_float), intent(out) :: wave(maxn)
    integer :: nsym,nsps,nwave,i,it(103)
    real, allocatable :: w(:)
    complex, allocatable :: cw(:)
    ftx_wave=0
    if(mode.eq.8) then
       nsym=79
       nsps=nint(1920*fs/12000.0)
       nwave=nsym*nsps
    else
       nsym=103
       nsps=nint(576*fs/12000.0)
       nwave=(nsym+2)*nsps
    endif
    if(nwave.gt.maxn) return
    allocate(w(nwave),cw(nwave))
    do i=1,nsym
       it(i)=itone(i)
    enddo
    if(mode.eq.8) then
       call gen_ft8wave(it,nsym,nsps,2.0,fs,f0,cw,w,0,nwave)
    else
       call gen_ft4wave(it,nsym,nsps,fs,f0,cw,w,0,nwave)
    endif
    wave(1:nwave)=w
    ftx_wave=nwave
  end function ftx_wave

  ! Forget hashed callsigns etc. is not needed; set own call for hashing.
  subroutine ftx_set_calls(mycall,hiscall) bind(C,name="ftx_set_calls")
    use packjt77
    character(kind=c_char), dimension(*), intent(in) :: mycall,hiscall
    character(len=13) :: a,b
    call c2f(mycall,a)
    call c2f(hiscall,b)
    mycall13=a
    dxcall13=b
  end subroutine ftx_set_calls

end module ftx_capi
